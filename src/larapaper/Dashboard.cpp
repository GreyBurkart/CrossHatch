#include "Dashboard.h"

#if CROSSINK_APP_CAP_LARAPAPER
#include <ArduinoJson.h>
#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#ifdef SIMULATOR
#include <WiFi.h>
#else
#include <esp_mac.h>
#endif

#include <cstdio>
#include <cstring>

#include "Epub/converters/PngToFramebufferConverter.h"
#include "Epub/image/OptimizerCachePublish.h"
#include "network/HttpDownloader.h"
#include "util/UrlUtils.h"

namespace larapaper {
namespace {
constexpr char CACHE[] = "/.crosspoint/larapaper.img";
constexpr char BACKUP[] = "/.crosspoint/larapaper.bak";
constexpr char STAGING[] = "/.crosspoint/larapaper.tmp";
constexpr size_t MAX_METADATA = 8192;
constexpr size_t MAX_IMAGE = 2 * 1024 * 1024;

bool validUrl(const std::string& url) {
  if (!url.starts_with("http://") && !url.starts_with("https://")) return false;
  const size_t host = url.find("://") + 3;
  if (host == url.size() || url[host] == '/' || url[host] == ':') return false;
  if (url.find_first_of("@\\#", host) != std::string::npos) return false;
  for (unsigned char c : url) {
    if (c <= ' ' || c == 127) return false;
  }
  return true;
}

std::string requestImageUrl(const std::string& server, const char* token, const std::string& deviceId) {
  // The metadata outlives the HTTP callback. Bound it off-stack and release it before decoding the image.
  auto body = makeUniqueNoThrow<char[]>(MAX_METADATA);
  if (!body) {
    LOG_ERR("LARA", "Metadata allocation failed");
    return {};
  }
  size_t used = 0;
  const HttpDownloader::RequestHeader headers[] = {{"ID", deviceId.c_str()}, {"Access-Token", token}};
  HttpDownloader::DownloadOptions options;
  options.headers = headers;
  const auto append = [&](const uint8_t* bytes, size_t len) {
    if (len > MAX_METADATA - used) return false;
    memcpy(body.get() + used, bytes, len);
    used += len;
    return true;
  };
  const auto url = UrlUtils::buildUrl(server, "api/display");
  if (HttpDownloader::streamUrl(url, append, nullptr, "", "", options) != HttpDownloader::OK) return {};

  JsonDocument doc;
  if (deserializeJson(doc, body.get(), used) || (doc["status"] | -1) != 0) return {};
  const char* path = doc["image_url"] | "";
  if (!*path) return {};
  const auto image = UrlUtils::buildUrl(server, path);
  if (!validUrl(image) || (UrlUtils::isHttpsUrl(server) && !UrlUtils::isHttpsUrl(image))) return {};
  return image;
}

bool drawImage(GfxRenderer& renderer, const char* path) {
  FsFile file;
  if (!Storage.openFileForRead("LARA", path, file)) return false;
  uint8_t magic[8];
  constexpr uint8_t pngMagic[] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
  if (file.size() > MAX_IMAGE || file.read(magic, sizeof(magic)) != sizeof(magic)) {
    file.close();
    return false;
  }

  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  renderer.clearScreen();
  if (magic[0] == 'B' && magic[1] == 'M') {
    Bitmap bitmap(file, true);
    const bool drawn = bitmap.parseHeaders() == BmpReaderError::Ok && bitmap.getWidth() == width &&
                       bitmap.getHeight() == height && renderer.drawBitmap(bitmap, 0, 0, width, height);
    file.close();
    return drawn;
  }

  // PNGdec can finish after the last scanline even if the file was cut short.
  constexpr uint8_t end[] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 174, 66, 96, 130};
  uint8_t tail[sizeof(end)];
  const bool complete = memcmp(magic, pngMagic, sizeof(magic)) == 0 && file.size() >= sizeof(end) &&
                        file.seek(file.size() - sizeof(end)) && file.read(tail, sizeof(tail)) == sizeof(tail) &&
                        memcmp(tail, end, sizeof(end)) == 0;
  file.close();  // The PNG decoder must reopen this path on SdFat.
  if (!complete) return false;

  ImageDimensions dimensions;
  if (!PngToFramebufferConverter::getDimensionsStatic(path, dimensions) || dimensions.width != width ||
      dimensions.height != height)
    return false;
  RenderConfig config{};
  config.maxWidth = width;
  config.maxHeight = height;
  config.useExactDimensions = true;
  PngToFramebufferConverter converter;
  if (!converter.decodeToFramebuffer(path, renderer, config)) return false;
  renderer.preserveImagePolarity(0, 0, width, height);
  return true;
}

bool drawLandscape(GfxRenderer& renderer, const char* path) {
  const auto previous = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::LandscapeCounterClockwise);
  if (drawImage(renderer, path)) return true;
  renderer.setOrientation(previous);
  LOG_ERR("LARA", "Invalid dashboard image or dimensions");
  return false;
}
}  // namespace

bool validServer(const std::string& url) { return validUrl(url) && url.find('?') == std::string::npos; }

bool validToken(const std::string& token) {
  for (unsigned char c : token) {
    if (c <= ' ' || c > '~') return false;
  }
  return !token.empty();
}

std::string stationId() {
  uint8_t mac[6]{};
#ifdef SIMULATOR
  WiFi.macAddress(mac);
#else
  if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
    LOG_ERR("LARA", "Could not read Wi-Fi MAC");
    return {};
  }
#endif
  char id[18];
  snprintf(id, sizeof(id), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return id;
}

bool download(const std::string& server, const char* token, const std::string& deviceId) {
  if (!validServer(server) || !validToken(token) || deviceId.empty()) return false;
  const auto image = requestImageUrl(server, token, deviceId);
  if (image.empty()) {
    LOG_ERR("LARA", "Display request failed or missing image");
    return false;
  }
  FsFile output;
  if (!Storage.openFileForWrite("LARA", STAGING, output)) return false;
  size_t received = 0;
  const auto write = [&](const uint8_t* bytes, size_t len) {
    if (len > MAX_IMAGE - received || output.write(bytes, len) != len) return false;
    received += len;
    return true;
  };
  // The image may be on a separate storage host. Only the display request carries credentials.
  const bool ok = HttpDownloader::streamUrl(image, write) == HttpDownloader::OK && received && output.sync();
  if (!output.close() || !ok) {
    LOG_ERR("LARA", "Image transfer failed");
    Storage.remove(STAGING);
    return false;
  }
  return true;
}

bool publishAndDraw(GfxRenderer& renderer) {
  // Validate in the existing framebuffer before publishing either the file or the display.
  const auto previous = renderer.getOrientation();
  if (drawLandscape(renderer, STAGING) && OptimizerFormat::publishCache(Storage, STAGING, CACHE, BACKUP)) return true;
  renderer.setOrientation(previous);
  LOG_ERR("LARA", "Dashboard cache update failed");
  Storage.remove(STAGING);
  return false;
}

bool drawCached(GfxRenderer& renderer) {
  // A power loss between the two FAT renames can leave just the backup. Read it even on a read-only card.
  if (Storage.exists(CACHE)) return drawLandscape(renderer, CACHE);
  return Storage.exists(BACKUP) && drawLandscape(renderer, BACKUP);
}
}  // namespace larapaper
#endif
