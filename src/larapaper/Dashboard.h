#pragma once

#include "AppCapabilities.h"
#if CROSSINK_APP_CAP_LARAPAPER
#include <string>

class GfxRenderer;

namespace larapaper {
bool validServer(const std::string& url);
bool validToken(const std::string& token);
std::string stationId();

// Only download() uses Wi-Fi. Successful draws leave the renderer in landscape until the activity exits.
bool download(const std::string& server, const char* token, const std::string& deviceId);
bool publishAndDraw(GfxRenderer& renderer);
bool drawCached(GfxRenderer& renderer);
}  // namespace larapaper
#endif
