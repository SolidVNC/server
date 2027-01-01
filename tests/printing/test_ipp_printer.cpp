// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "printing/ipp_printer.h"
#include "solidvnc/base/files.h"
#include "solidvnc/base/disk_file.h"
#include "support/fake_platform.h"
#include "support/print_program.h"
#include "support/temporary_directory.h"

using namespace solidvnc;
using namespace solidvnc::server;

namespace {

constexpr int kPending = 3;
constexpr int kProcessing = 5;
constexpr int kCanceled = 7;
constexpr int kAborted = 8;
constexpr int kCompleted = 9;

/** A printer, and a program that prints. */
class Fixture {
public:
    Fixture() { printer.setPrinter({.name = "Office", .pdf = true, .twoSides = true}, 12); }

    TemporaryDirectory directory;
    std::vector<ReceivedDocument> documents;
    IppPrinter printer{directory.path() + "/print", [this](const ReceivedDocument& document) { documents.push_back(document); }};
    PrintProgram program{printer.address()};
};

}  // namespace

TEST_CASE("each printer has its own address, because Windows refuses a printer that it knows") {
    Fixture f;
    const std::string before = f.printer.address();
    f.printer.setPrinter({.name = "Second"}, 2);
    CHECK(f.printer.address() != before);
}

TEST_CASE("the virtual printer receives a document with its settings") {
    Fixture f;
    const std::string pdf(300'000, 'p');
    const IppMessage answer = f.program.perform(2, {{"job-name", {{IppTag::Name, "Report"}}},
                                                    {"document-format", {{IppTag::MimeType, "application/pdf"}}},
                                                    {"copies", {IppValue::integer(4)}},
                                                    {"sides", {{IppTag::Keyword, "two-sided-short-edge"}}},
                                                    {"print-color-mode", {{IppTag::Keyword, "monochrome"}}}}, pdf);
    CHECK(answer.code == 0);
    CHECK(answer.id == 7);
    REQUIRE(f.documents.size() == 1);
    const ReceivedDocument& document = f.documents[0];
    CHECK(document.owner == 12);
    CHECK(document.settings == PrintJob{"Report", PrintFormat::Pdf, PrintSides::TwoShortEdge, false, 4});
    CHECK(readFile(document.path) == pdf);

    CHECK(answer.number("job-id", 0) == document.job);
    CHECK(f.program.state(document.job) == kProcessing);
    SUBCASE("the client has the document") {
        f.printer.finish(document.job, true);
        CHECK(f.program.state(document.job) == kCompleted);
        CHECK(f.program.perform(8, {{"job-id", {IppValue::integer(document.job)}}}).code == 0x0404);
    }
    SUBCASE("the client does not get the document") {
        f.printer.finish(document.job, false);
        CHECK(f.program.state(document.job) == kAborted);
    }
    SUBCASE("a person cancels the job") {
        CHECK(f.program.perform(8, {{"job-id", {IppValue::integer(document.job)}}}).code == 0);
        f.printer.finish(document.job, true);
        CHECK(f.program.state(document.job) == kCanceled);
    }
}

TEST_CASE("the document can come after the job, in parts") {
    Fixture f;
    const IppMessage job = f.program.perform(5);
    const int number = job.number("job-id", 0);
    CHECK(job.number("job-state", 0) == kPending);
    const IppMessage request{1, 1, 6, 1, {{IppTag::OperationGroup, {{"job-id", {IppValue::integer(number)}}, {"document-format", {{IppTag::MimeType, "application/pdf"}}}}}}};
    const std::string head = request.bytes();
    std::string size;
    for (std::size_t rest = head.size(); rest > 0; rest /= 16) size.insert(size.begin(), "0123456789abcdef"[rest % 16]);
    CHECK(f.program.send("POST /ipp/print HTTP/1.1\r\nHost: localhost:1\r\nContent-Type: application/ipp\r\nTransfer-Encoding: chunked\r\nExpect: 100-continue\r\n\r\n") ==
          "HTTP/1.1 100 Continue");
    CHECK(f.program.send(size + "\r\n" + head + "\r\n3\r\nabc\r\n2\r\nde\r\n0\r\n\r\n") == "HTTP/1.1 200 OK");
    CHECK(IppMessage::read(f.program.stream()).code == 0);
    REQUIRE(f.documents.size() == 1);
    CHECK(readFile(f.documents[0].path) == "abcde");
    CHECK(f.documents[0].settings.title == "Document");
}

TEST_CASE("the virtual printer has the properties of the printer at the client") {
    Fixture f;
    const auto texts = [&](const char* name) {
        std::vector<std::string> result;
        const IppMessage answer = f.program.perform(11, {{"requested-attributes", {{IppTag::Keyword, name}}}});
        if (const IppAttribute* attribute = answer.find(name)) {
            for (const IppValue& value : attribute->values) result.push_back(value.data);
        }
        return result;
    };
    using Texts = std::vector<std::string>;
    CHECK(texts("printer-info") == Texts{"Office"});
    CHECK(texts("printer-name") == Texts{"Office (SolidVNC)"});
    CHECK(texts("document-format-supported") == Texts{"application/pdf", "image/pwg-raster"});
    CHECK(texts("sides-supported") == Texts{"one-sided", "two-sided-long-edge", "two-sided-short-edge"});
    CHECK(texts("media-default") == Texts{"iso_a4_210x297mm"});
    f.printer.setPrinter({.name = "Label", .color = false, .paperWidth = 1003, .paperHeight = 1500}, 1);
    CHECK(texts("document-format-supported") == Texts{"image/pwg-raster"});
    CHECK(texts("sides-supported") == Texts{"one-sided"});
    CHECK(texts("print-color-mode-supported") == Texts{"monochrome"});
    CHECK(texts("media-default") == Texts{"custom_100.3x150.0mm_100.3x150.0mm"});
}

TEST_CASE("the virtual printer refuses incorrect requests") {
    Fixture f;
    SUBCASE("there is no printer") {
        f.printer.setPrinter({}, 0);
        CHECK(f.program.print("application/pdf", "text").code == 0x0506);
    }
    SUBCASE("the type of the document") { CHECK(f.program.print("application/postscript", "%!").code == 0x040A); }
    SUBCASE("the client has no PDF") {
        f.printer.setPrinter({.name = "Office"}, 1);
        CHECK(f.program.print("application/pdf", "text").code == 0x040A);
    }
    SUBCASE("page images that are not correct") {
        CHECK(f.program.print("image/pwg-raster", "RaS2 and then wrong data").code == 0x0411);
        CHECK(listDirectory(f.directory.path() + "/print").empty());
    }
    SUBCASE("a different job") { CHECK(f.program.perform(9, {{"job-id", {IppValue::integer(99)}}}).code == 0x0406); }
    SUBCASE("a different function") { CHECK(f.program.perform(0x4001).code == 0x0501); }
    SUBCASE("a page in a browser with a changed name") {
        CHECK(f.program.send("POST /ipp/print HTTP/1.1\r\nHost: example.com:1\r\nContent-Type: application/ipp\r\nContent-Length: 0\r\n\r\n") ==
              "HTTP/1.1 403 Forbidden");
    }
    SUBCASE("a form in a browser") {
        CHECK(f.program.send("POST /ipp/print HTTP/1.1\r\nHost: 127.0.0.1:1\r\nContent-Type: text/plain\r\nContent-Length: 0\r\n\r\n") ==
              "HTTP/1.1 403 Forbidden");
    }
    CHECK(f.documents.empty());
}
