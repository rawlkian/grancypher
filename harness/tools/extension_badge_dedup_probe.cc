#include "grancypher/host/extension_badge.h"
#include <cassert>
#include <iostream>
int main() {
  using namespace grancypher;
  std::map<std::string, ExtensionBadgeInfo> delivered;
  ExtensionBadgeInfo badge;
  badge.extension_id = "extension"; badge.answered = true;
  badge.text = "2"; badge.icon_data_url = "data:image/png;base64,first";
  auto filter = [&](ExtensionBadgeInfo value) {
    std::vector<ExtensionBadgeInfo> batch{value};
    FilterUnchangedExtensionBadges(batch, delivered); return batch;
  };
  assert(filter(badge).size() == 1);
  assert(filter(badge).empty());
  badge.side_panel_urls = {"chrome-extension://extension/panel.html"};
  auto commands = filter(badge);
  assert(commands.size() == 1 && !commands[0].answered);
  assert(commands[0].side_panel_urls == badge.side_panel_urls);
  assert(filter(badge).size() == 1); // distinct same-URL requests must survive
  badge.side_panel_urls.clear(); badge.text.clear();
  assert(filter(badge).size() == 1); // clearing a badge is a real change
  badge.icon_data_url = "data:image/png;base64,second";
  assert(filter(badge).size() == 1);
  badge.answered = false;
  assert(filter(badge).empty()); // unavailable worker must not clear state
  std::cout << "PASS: visuals deduplicated; clear, icon changes and panel commands preserved\n";
}
