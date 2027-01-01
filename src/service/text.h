// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <string_view>
#include <vector>

/** Small text functions of the service. */
namespace solidvnc::server {

/**
 * Remove the spaces at the two ends.
 * @param text  The text.
 */
std::string_view trim(std::string_view text);

/**
 * Divide a text. The result also has the empty parts.
 * @param text        The text.
 * @param separators  Each of these characters is a separator.
 */
std::vector<std::string_view> split(std::string_view text, std::string_view separators);

/**
 * Change the letters A to Z to small letters. Other characters do not change.
 * @param text  The text.
 */
std::string lowerCase(std::string_view text);

}  // namespace solidvnc::server
