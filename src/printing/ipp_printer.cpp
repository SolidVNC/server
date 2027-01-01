// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "ipp_printer.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <utility>

#include "service/text.h"
#include "solidvnc/base/disk_stream.h"
#include "solidvnc/base/files.h"
#include "solidvnc/print/page_images.h"
#include "solidvnc/server/printer_queue.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kPath = "/ipp/print";
constexpr const char* kIppType = "application/ipp";
constexpr const char* kPdf = "application/pdf";
constexpr const char* kRaster = "image/pwg-raster";
constexpr std::size_t kMaxConnections = 16;
constexpr std::size_t kMaxJobs = 100;  ///< The jobs in the memory. Almost all of them ended.
constexpr int kMargin = 423;           ///< 1/6 inch, in 0.01 mm.

/** The operations, with the numbers of the protocol. */
enum class Operation : std::uint16_t {
    PrintJob = 0x0002,
    ValidateJob = 0x0004,
    CreateJob = 0x0005,
    SendDocument = 0x0006,
    CancelJob = 0x0008,
    GetJobAttributes = 0x0009,
    GetJobs = 0x000A,
    GetPrinterAttributes = 0x000B,
};
constexpr Operation kOperations[] = {Operation::PrintJob,         Operation::ValidateJob, Operation::CreateJob,
                                     Operation::SendDocument,     Operation::CancelJob,   Operation::GetJobAttributes,
                                     Operation::GetJobs,          Operation::GetPrinterAttributes};

/** The results, with the numbers of the protocol. */
enum class Status : std::uint16_t {
    Ok = 0x0000,
    BadRequest = 0x0400,
    NotPossible = 0x0404,
    NotFound = 0x0406,
    FormatNotSupported = 0x040A,
    DocumentError = 0x0411,
    InternalError = 0x0500,
    OperationNotSupported = 0x0501,
    NotAccepting = 0x0506,
};

/** The printer refuses a request. */
class Refusal : public std::runtime_error {
public:
    /**
     * @param status  The result for the program that prints.
     * @param text    The cause for a person.
     */
    Refusal(Status value, const std::string& text) : std::runtime_error(text), status(value) {}
    const Status status;
};

/** A size of paper, in 0.01 mm. */
struct Paper {
    std::string name;
    int width;
    int height;
};

/**
 * Get the sizes of paper, with that of the printer first.
 * @param printer  The printer at the client.
 */
std::vector<Paper> papersOf(const Printer& printer) {
    static const std::vector<Paper> known{
        {"iso_a4_210x297mm", 21000, 29700},      {"na_letter_8.5x11in", 21590, 27940},
        {"na_legal_8.5x14in", 21590, 35560},     {"iso_a3_297x420mm", 29700, 42000},
        {"na_ledger_11x17in", 27940, 43180},     {"iso_a5_148x210mm", 14800, 21000},
        {"iso_b5_176x250mm", 17600, 25000},      {"na_executive_7.25x10.5in", 18415, 26670}};
    std::vector<Paper> result = known;
    const int width = printer.paperWidth * 10;
    const int height = printer.paperHeight * 10;
    if (width <= 0 || height <= 0) return result;
    constexpr int kTolerance = 50;
    const auto same = std::ranges::find_if(result, [&](const Paper& paper) {
        return std::abs(paper.width - width) <= kTolerance && std::abs(paper.height - height) <= kTolerance;
    });
    if (same != result.end()) {
        std::rotate(result.begin(), same, same + 1);
        return result;
    }
    const auto millimeters = [](int value) { return std::to_string(value / 100) + "." + std::to_string(value % 100 / 10); };
    const std::string size = millimeters(width) + "x" + millimeters(height) + "mm";
    result.insert(result.begin(), {"custom_" + size + "_" + size, width, height});
    return result;
}

/**
 * Make the value "media-size".
 * @param paper  The paper.
 */
IppValue sizeOf(const Paper& paper) {
    return {IppTag::Collection, {}, {{"x-dimension", {IppValue::integer(paper.width)}}, {"y-dimension", {IppValue::integer(paper.height)}}}};
}

/**
 * Make the value "media-col".
 * @param paper  The paper.
 */
IppValue mediaOf(const Paper& paper) {
    IppValue result{IppTag::Collection, {}, {{"media-size", {sizeOf(paper)}}}};
    for (const char* side : {"top", "bottom", "left", "right"}) {
        result.members.push_back({std::string("media-") + side + "-margin", {IppValue::integer(kMargin)}});
    }
    return result;
}

/**
 * Get the texts for the two sides of the paper.
 * @param sides  The sides.
 */
std::string nameOf(PrintSides sides) {
    switch (sides) {
        case PrintSides::TwoLongEdge: return "two-sided-long-edge";
        case PrintSides::TwoShortEdge: return "two-sided-short-edge";
        case PrintSides::One: break;
    }
    return "one-sided";
}

/**
 * Get the settings of a request.
 * @param request  The request.
 * @param printer  The printer at the client.
 */
PrintJob settingsOf(const IppMessage& request, const Printer& printer) {
    PrintJob result;
    for (const char* name : {"document-name", "job-name"}) {
        if (const std::string title = request.text(name); !title.empty()) result.title = title.substr(0, kMaxPrintTitle);
    }
    if (result.title.empty()) result.title = "Document";
    const std::string sides = request.text("sides");
    for (const PrintSides value : {PrintSides::TwoLongEdge, PrintSides::TwoShortEdge}) {
        if (printer.twoSides && sides == nameOf(value)) result.sides = value;
    }
    result.color = printer.color && request.text("print-color-mode") != "monochrome";
    result.copies = std::clamp(request.number("copies", 1), 1, kMaxPrintCopies);
    return result;
}

}  // namespace

std::string randomName() {
    std::array<std::uint8_t, 16> bytes;
    tls::randomBytes(bytes);
    std::string result;
    for (const std::uint8_t byte : bytes) result += {"0123456789abcdef"[byte >> 4], "0123456789abcdef"[byte & 15]};
    return result;
}

std::string randomId() {
    std::string result = randomName();
    result[12] = '4';
    result[16] = '8';
    for (const std::size_t position : {20, 16, 12, 8}) result.insert(position, 1, '-');
    return result;
}

IppPrinter::IppPrinter(std::string directory, Receiver receiver)
    : directory_(std::move(directory)), receiver_(std::move(receiver)), listener_({"127.0.0.1", 0}) {
    makeDirectory(directory_);
    thread_ = std::thread([this] { accept(); });
}

IppPrinter::~IppPrinter() {
    listener_.stop();
    thread_.join();
}

std::string IppPrinter::address() const { return "ipp://127.0.0.1:" + std::to_string(listener_.port()) + kPath + "/" + id_; }

void IppPrinter::setPrinter(const Printer& printer, int owner) {
    const std::scoped_lock lock(mutex_);
    printer_ = printer;
    owner_ = owner;
    id_ = randomId();
}

void IppPrinter::setState(Job& job, JobState state) {
    job.state = state;
    if (state != JobState::Pending && state != JobState::Processing) job.ended = Clock::now();
}

void IppPrinter::finish(int number, bool done) {
    const std::scoped_lock lock(mutex_);
    const auto job = jobs_.find(number);
    if (job != jobs_.end() && job->second.state == JobState::Processing) {
        setState(job->second, done ? JobState::Completed : JobState::Aborted);
    }
}

std::int32_t IppPrinter::uptime(Clock::time_point time) const {
    // The protocol does not permit 0.
    return static_cast<std::int32_t>(std::chrono::duration_cast<std::chrono::seconds>(time - started_).count()) + 1;
}

void IppPrinter::accept() {
    while (auto stream = listener_.accept()) {
        connections_.remove_if([](Connection& connection) {
            if (!connection.ended) return false;
            connection.thread.join();
            return true;
        });
        if (connections_.size() >= kMaxConnections) continue;
        Connection& connection = connections_.emplace_back();
        connection.stream = std::move(stream);
        connection.thread = std::thread([this, &connection] {
            serve(*connection.stream);
            connection.stream->shutdown();
            connection.ended = true;
        });
    }
    for (Connection& connection : connections_) {
        connection.stream->shutdown();
        connection.thread.join();
    }
}

void IppPrinter::serve(TcpStream& stream) {
    try {
        LocalHttp http(stream);
        for (LocalHttp::Request request; http.next(request);) {
            // A web page in a browser can also send requests to this computer. It cannot send
            // this type without a permission, and with a changed DNS name the host is different.
            const std::string host = request.header("host");
            const std::string name = host.substr(0, host.rfind(':'));
            if (request.method != "POST" || !request.path.starts_with(kPath) ||
                !request.header("content-type").starts_with(kIppType) || (name != "127.0.0.1" && name != "localhost")) {
                http.answer("403 Forbidden\r\nConnection: close", {}, {});
                return;
            }
            const IppMessage message = IppMessage::read(http.body());
            const IppMessage answer = perform(message, http.body());
            // The next request starts after the remaining data.
            std::array<std::uint8_t, 4096> ignored;
            while (http.body().readSome(ignored) != 0) {
            }
            http.answer("200 OK", kIppType, answer.bytes());
        }
    } catch (const std::exception&) {
        // The program that prints closed the connection, or it is not a print system.
    }
}

IppMessage IppPrinter::perform(const IppMessage& request, InputStream& body) {
    IppMessage answer{request.major, request.minor, 0, request.id};
    IppGroup operation{IppTag::OperationGroup};
    operation.add("attributes-charset", IppTag::Charset, {"utf-8"});
    operation.add("attributes-natural-language", IppTag::Language, {"en"});
    answer.groups.push_back(operation);
    const auto refuse = [&](Status status, const std::string& text) {
        answer.code = static_cast<std::uint16_t>(status);
        answer.groups.resize(1);
        answer.groups.front().add("status-message", IppTag::Text, {text});
    };
    try {
        if (request.major < 1 || request.major > 2) throw Refusal(Status::BadRequest, "This version of IPP is not supported.");
        switch (static_cast<Operation>(request.code)) {
            case Operation::PrintJob: createJob(request, answer, &body); break;
            case Operation::CreateJob:
            case Operation::ValidateJob: createJob(request, answer, nullptr); break;
            case Operation::SendDocument: sendDocument(request, answer, body); break;
            case Operation::CancelJob: cancelJob(request); break;
            case Operation::GetJobAttributes:
            case Operation::GetJobs: describeJobs(request, answer); break;
            case Operation::GetPrinterAttributes: describePrinter(request, answer); break;
            default: throw Refusal(Status::OperationNotSupported, "The printer does not have this function.");
        }
    } catch (const Refusal& refusal) {
        refuse(refusal.status, refusal.what());
    } catch (const std::exception& error) {
        refuse(Status::InternalError, error.what());
    }
    return answer;
}

std::map<int, IppPrinter::Job>::iterator IppPrinter::findJob(const IppMessage& request) {
    int number = request.number("job-id", 0);
    if (number == 0) {
        // A program can also give the address of the job, which has the number at its end.
        const std::string uri = request.text("job-uri");
        number = std::atoi(uri.substr(uri.rfind('/') + 1).c_str());
    }
    const auto job = jobs_.find(number);
    if (job == jobs_.end()) throw Refusal(Status::NotFound, "There is no such print job.");
    return job;
}

void IppPrinter::createJob(const IppMessage& request, IppMessage& answer, InputStream* document) {
    int number = 0;
    {
        const std::scoped_lock lock(mutex_);
        if (printer_.name.empty()) throw Refusal(Status::NotAccepting, "No connected user has a printer.");
        if (static_cast<Operation>(request.code) == Operation::ValidateJob) return;
        for (auto job = jobs_.begin(); job != jobs_.end() && jobs_.size() >= kMaxJobs;) {
            const bool active = job->second.state == JobState::Pending || job->second.state == JobState::Processing;
            job = active ? std::next(job) : jobs_.erase(job);
        }
        if (jobs_.size() >= kMaxJobs) throw Refusal(Status::NotAccepting, "There are too many print jobs.");
        number = ++lastJob_;
        jobs_[number] = {owner_, request.text("requesting-user-name"), settingsOf(request, printer_), JobState::Pending, Clock::now(), {}};
    }
    if (document) receive(number, request, *document);
    const std::scoped_lock lock(mutex_);
    if (const auto job = jobs_.find(number); job != jobs_.end()) describe(number, job->second, answer);
}

void IppPrinter::sendDocument(const IppMessage& request, IppMessage& answer, InputStream& document) {
    int number = 0;
    {
        const std::scoped_lock lock(mutex_);
        number = findJob(request)->first;
    }
    receive(number, request, document);
    const std::scoped_lock lock(mutex_);
    describe(number, findJob(request)->second, answer);
}

void IppPrinter::receive(int number, const IppMessage& request, InputStream& in) {
    ReceivedDocument document{number, 0, joinPath(directory_, randomName()), {}};
    {
        const std::scoped_lock lock(mutex_);
        Job& job = jobs_.at(number);
        if (job.state != JobState::Pending || std::exchange(job.document, true)) {
            throw Refusal(Status::NotPossible, "The print job already has a document.");
        }
        const std::string format = request.text("document-format");
        job.settings.format = format == kPdf ? PrintFormat::Pdf : PrintFormat::PageImages;
        if ((format != kPdf && format != kRaster) || !printer_.accepts(job.settings.format)) {
            setState(job, JobState::Aborted);
            throw Refusal(Status::FormatNotSupported, "The printer does not accept this type of document.");
        }
        setState(job, JobState::Processing);
        document.settings = job.settings;
        document.owner = job.owner;
    }
    try {
        const auto out = createDiskStream(document.path);
        if (document.settings.format == PrintFormat::PageImages) {
            print::convertRaster(in, *out);
        } else {
            std::array<std::uint8_t, 65536> block;
            while (const std::size_t size = in.readSome(block)) out->write(std::span(block).first(size));
        }
    } catch (const std::exception& error) {
        removeFile(document.path);
        finish(number, false);
        throw Refusal(Status::DocumentError, error.what());
    }
    {
        // A person can cancel the job while the document comes.
        const std::scoped_lock lock(mutex_);
        if (jobs_.at(number).state != JobState::Processing) {
            removeFile(document.path);
            return;
        }
    }
    receiver_(document);
}

void IppPrinter::cancelJob(const IppMessage& request) {
    const std::scoped_lock lock(mutex_);
    Job& job = findJob(request)->second;
    if (job.state != JobState::Pending && job.state != JobState::Processing) {
        throw Refusal(Status::NotPossible, "The print job already ended.");
    }
    setState(job, JobState::Canceled);
}

void IppPrinter::describe(int number, const Job& job, IppMessage& answer) const {
    IppGroup& group = answer.groups.emplace_back(IppGroup{IppTag::JobGroup});
    const char* reason = "none";
    if (job.state == JobState::Completed) reason = "job-completed-successfully";
    if (job.state == JobState::Canceled) reason = "job-canceled-by-user";
    if (job.state == JobState::Aborted) reason = "aborted-by-system";
    const auto time = [&](Clock::time_point value) { return IppValue::integer(value == Clock::time_point{} ? 0 : uptime(value)); };
    group.add("job-id", {IppValue::integer(number)});
    group.add("job-uri", IppTag::Uri, {address() + "/" + std::to_string(number)});
    group.add("job-printer-uri", IppTag::Uri, {address()});
    group.add("job-name", IppTag::Name, {job.settings.title});
    group.add("job-originating-user-name", IppTag::Name, {job.user});
    group.add("job-state", {IppValue::integer(static_cast<int>(job.state), IppTag::Enum)});
    group.add("job-state-reasons", IppTag::Keyword, {reason});
    group.add("time-at-creation", {time(job.created)});
    group.add("time-at-completed", {time(job.ended)});
    group.add("job-printer-up-time", {IppValue::integer(uptime(Clock::now()))});
}

void IppPrinter::describeJobs(const IppMessage& request, IppMessage& answer) {
    const std::scoped_lock lock(mutex_);
    if (static_cast<Operation>(request.code) == Operation::GetJobAttributes) {
        const auto job = findJob(request);
        return describe(job->first, job->second, answer);
    }
    const bool completed = request.text("which-jobs") == "completed";
    int limit = request.number("limit", static_cast<int>(kMaxJobs));
    for (const auto& [number, job] : jobs_) {
        const bool active = job.state == JobState::Pending || job.state == JobState::Processing;
        if (active != completed && limit-- > 0) describe(number, job, answer);
    }
}

void IppPrinter::describePrinter(const IppMessage& request, IppMessage& answer) {
    const std::scoped_lock lock(mutex_);
    const Printer& printer = printer_;
    const bool ready = !printer.name.empty();
    const bool busy = std::ranges::any_of(jobs_, [](const auto& item) { return item.second.state == JobState::Processing; });
    const int dpi = printer.dpi > 0 ? std::clamp(printer.dpi, 75, 1200) : 300;
    const std::vector<Paper> papers = papersOf(printer);

    IppGroup group{IppTag::PrinterGroup};
    const auto keywords = [&](const char* name, const std::vector<std::string>& texts) { group.add(name, IppTag::Keyword, texts); };
    const auto number = [&](const char* name, std::int32_t value) { group.add(name, {IppValue::integer(value)}); };

    group.add("charset-configured", IppTag::Charset, {"utf-8"});
    group.add("charset-supported", IppTag::Charset, {"utf-8"});
    group.add("natural-language-configured", IppTag::Language, {"en"});
    group.add("generated-natural-language-supported", IppTag::Language, {"en"});
    keywords("ipp-versions-supported", {"1.1", "2.0"});
    std::vector<IppValue> operations;
    for (const Operation operation : kOperations) operations.push_back(IppValue::integer(static_cast<int>(operation), IppTag::Enum));
    group.add("operations-supported", operations);
    keywords("uri-security-supported", {"none"});
    keywords("uri-authentication-supported", {"none"});
    group.add("printer-uri-supported", IppTag::Uri, {address()});

    group.add("printer-name", IppTag::Name, {printer.name.empty() ? "SolidVNC" : printer.name + kPrinterSuffix});
    group.add("printer-info", IppTag::Text, {printer.name.empty() ? "SolidVNC" : printer.name});
    group.add("printer-make-and-model", IppTag::Text, {"SolidVNC Remote Printer"});
    // Windows uses these values to find the driver for all printers.
    group.add("printer-device-id", IppTag::Text, {"MFG:SolidVNC;MDL:Remote Printer;CMD:" + std::string(printer.accepts(PrintFormat::Pdf) ? "PDF," : "") + "PWGRaster;"});
    group.add("printer-uuid", IppTag::Uri, {"urn:uuid:" + id_});
    keywords("ipp-features-supported", {"ipp-everywhere"});
    group.add("printer-state", {IppValue::integer(!ready ? 5 : busy ? 4 : 3, IppTag::Enum)});
    keywords("printer-state-reasons", {ready ? "none" : "offline-report"});
    group.add("printer-is-accepting-jobs", {IppValue::boolean(ready)});
    number("printer-up-time", uptime(Clock::now()));
    number("queued-job-count", static_cast<int>(std::ranges::count_if(jobs_, [](const auto& item) {
        return item.second.state == JobState::Pending || item.second.state == JobState::Processing;
    })));
    group.add("color-supported", {IppValue::boolean(printer.color)});
    keywords("compression-supported", {"none"});
    keywords("pdl-override-supported", {"attempted"});
    keywords("which-jobs-supported", {"completed", "not-completed"});
    group.add("multiple-document-jobs-supported", {IppValue::boolean(false)});
    number("multiple-operation-time-out", 120);
    keywords("multiple-operation-time-out-action", {"abort-job"});
    keywords("job-creation-attributes-supported", {"copies", "media", "media-col", "print-color-mode", "sides"});

    std::vector<std::string> formats{kRaster};
    if (printer.accepts(PrintFormat::Pdf)) formats.insert(formats.begin(), kPdf);
    group.add("document-format-supported", IppTag::MimeType, formats);
    group.add("document-format-default", IppTag::MimeType, {formats.front()});
    group.add("pwg-raster-document-resolution-supported", {IppValue::resolution(dpi)});
    keywords("pwg-raster-document-type-supported", printer.color ? std::vector<std::string>{"srgb_8", "sgray_8"} : std::vector<std::string>{"sgray_8"});
    keywords("pwg-raster-document-sheet-back", {"normal"});
    group.add("printer-resolution-supported", {IppValue::resolution(dpi)});
    group.add("printer-resolution-default", {IppValue::resolution(dpi)});

    group.add("copies-supported", {IppValue::range(1, kMaxPrintCopies)});
    number("copies-default", 1);
    std::vector<std::string> sides{nameOf(PrintSides::One)};
    if (printer.twoSides) sides.insert(sides.end(), {nameOf(PrintSides::TwoLongEdge), nameOf(PrintSides::TwoShortEdge)});
    keywords("sides-supported", sides);
    keywords("sides-default", {sides.front()});
    keywords("print-color-mode-supported", printer.color ? std::vector<std::string>{"auto", "color", "monochrome"} : std::vector<std::string>{"monochrome"});
    keywords("print-color-mode-default", {printer.color ? "auto" : "monochrome"});

    std::vector<std::string> names;
    std::vector<IppValue> sizes, media;
    for (const Paper& paper : papers) {
        names.push_back(paper.name);
        sizes.push_back(sizeOf(paper));
        media.push_back(mediaOf(paper));
    }
    keywords("media-supported", names);
    keywords("media-default", {names.front()});
    keywords("media-ready", {names.front()});
    group.add("media-size-supported", sizes);
    group.add("media-col-database", media);
    group.add("media-col-default", {media.front()});
    group.add("media-col-ready", {media.front()});
    keywords("media-col-supported", {"media-size", "media-top-margin", "media-bottom-margin", "media-left-margin", "media-right-margin"});
    for (const char* side : {"top", "bottom", "left", "right"}) {
        group.add(std::string("media-") + side + "-margin-supported", {IppValue::integer(kMargin)});
    }

    // The request can name the attributes that it needs. The names of groups, such as "all", give all of them.
    if (const IppAttribute* requested = request.find("requested-attributes")) {
        std::set<std::string> wanted;
        for (const IppValue& value : requested->values) wanted.insert(value.data);
        const bool all = wanted.contains("all") || wanted.contains("printer-description") || wanted.contains("job-template");
        if (!all && !wanted.contains("media-col-database")) std::erase_if(group.attributes, [](const IppAttribute& item) { return item.name == "media-col-database"; });
        if (!all) std::erase_if(group.attributes, [&](const IppAttribute& item) { return !wanted.contains(item.name); });
    }
    answer.groups.push_back(std::move(group));
}

}  // namespace solidvnc::server
