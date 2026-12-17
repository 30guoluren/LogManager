#ifndef LOGMANAGER_ANALYSIS_MESSAGE_TEMPLATE_H
#define LOGMANAGER_ANALYSIS_MESSAGE_TEMPLATE_H

#include <string>
#include <string_view>

namespace logmanager {

// Return a deterministic, state-free template for grouping similar messages.
std::string normalize_message_template(std::string_view message);

}  // namespace logmanager

#endif
