#pragma once

#include "mtproto/details/mtproto_bypass_hosts.h"
#include "rpl/producer.h"

namespace WhiteFeatures::BypassHosts {

void init();
void syncFromSettings();
void setServerMirrors(const std::vector<QString> &mirrors);
void setServerMirrorHosts(const std::vector<QString> &hosts);

[[nodiscard]] rpl::producer<bool> ownMirrorWorkedValue();
[[nodiscard]] QString directAddress(int dc);

} // namespace AyuFeatures::BypassHosts
