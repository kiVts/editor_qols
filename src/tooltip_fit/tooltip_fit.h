#pragma once
#include <string>

namespace tooltip_fit {
// title / body: the tooltip's text now. Return true to take the tooltip; new_title / new_body start as the text now
// and are what it shows (leave them for a fit only).
using Rule = bool (*)(const std::string& title, const std::string& body, std::string& new_title, std::string& new_body);
void add(Rule rule);
// Watch the capsules (once, after the features added their rules). False without the SDK's native UI capabilities.
bool start();
} // namespace tooltip_fit
