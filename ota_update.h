#pragma once

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>

#include "firmware_version.h"
#include "ota_certs.h"

static const char* const RELEASE_API_URL =
  "https://api.github.com/repos/rafalantas/epaper-dashboard/releases/latest";
static const char* const RELEASE_ASSET_NAME = "epaper-dashboard-xiao-esp32c3.bin";

enum class OtaResult : uint8_t {
  NO_UPDATE,
  UPDATED,
  FAILED
};

static bool parseFirmwareVersion(const String& value, uint32_t parts[3]) {
  String version = value;
  if (version.startsWith("v")) version.remove(0, 1);
  unsigned int major = 0, minor = 0, patch = 0;
  char extra = 0;
  if (sscanf(version.c_str(), "%u.%u.%u%c", &major, &minor, &patch, &extra) != 3) {
    return false;
  }
  parts[0] = major;
  parts[1] = minor;
  parts[2] = patch;
  return true;
}


// Krotki powod ostatniej porazki (api/http403/net-1/json/brak pliku/pobier eN).
// Zapisywany w NVS i pokazywany w polu "OTA:" na ekranie.
static String g_otaFailReason;

// Pobiera caly JSON wydania do Stringa. Odpowiedz jest porownywana z
// Content-Length, bo czytanie strumienia bezposrednio do parsera potrafilo
// urwac sie w polowie (IncompleteInput). Bledy sieci i 5xx sa ponawiane.
static bool fetchReleaseBody(const char* label, const char* userAgent, String& body) {
  for (int attempt = 1; attempt <= 3; ++attempt) {
    if (attempt > 1) delay(2000);
    WiFiClientSecure secureClient;
    secureClient.setCACert(GITHUB_OTA_ROOTS);

    HTTPClient http;
    if (!http.begin(secureClient, RELEASE_API_URL)) {
      Serial.printf("%s: nie mozna otworzyc API GitHub (proba %d)\n", label, attempt);
      g_otaFailReason = "api";
      continue;
    }
    http.setTimeout(15000);
    http.setUserAgent(userAgent);
    http.addHeader("Accept", "application/vnd.github+json");
    http.addHeader("X-GitHub-Api-Version", "2022-11-28");

    const int status = http.GET();
    if (status != HTTP_CODE_OK) {
      Serial.printf("%s: GitHub API HTTP %d (proba %d)\n", label, status, attempt);
      http.end();
      g_otaFailReason = status > 0 ? String("http") + status : String("net") + status;
      if (status > 0 && status < 500) return false;  // 403/404: ponowienie nic nie da
      continue;
    }

    const int expected = http.getSize();  // -1 przy chunked
    if (expected > 32768) {
      Serial.printf("%s: odpowiedz za duza (%d B)\n", label, expected);
      http.end();
      g_otaFailReason = "za duze";
      return false;
    }
    body = http.getString();
    http.end();
    if (body.isEmpty() || (expected > 0 && (int)body.length() != expected)) {
      Serial.printf("%s: niekompletna odpowiedz %u/%d B (proba %d)\n",
        label, (unsigned)body.length(), expected, attempt);
      g_otaFailReason = "urwane";
      continue;
    }
    return true;
  }
  return false;
}

static bool fetchLatestFirmwareVersion(String* latestVersionOut = nullptr) {
  String latestVersion;
  {
    String body;
    if (!fetchReleaseBody("GH version", "epaper-dashboard-version", body)) return false;

    StaticJsonDocument<64> filter;
    filter["tag_name"] = true;
    StaticJsonDocument<256> release;
    const DeserializationError jsonError =
      deserializeJson(release, body, DeserializationOption::Filter(filter));
    if (jsonError != DeserializationError::Ok) {
      Serial.printf("GH version: blad JSON GitHub: %s\n", jsonError.c_str());
      return false;
    }
    latestVersion = release["tag_name"] | "";
  }

  uint32_t parsed[3];
  if (!parseFirmwareVersion(latestVersion, parsed)) {
    Serial.printf("GH version: nieprawidlowy tag '%s'\n", latestVersion.c_str());
    return false;
  }

  if (latestVersionOut != nullptr) *latestVersionOut = latestVersion;
  return true;
}

static bool isNewerFirmware(const String& latest, const String& current) {
  uint32_t latestParts[3], currentParts[3];
  if (!parseFirmwareVersion(latest, latestParts) ||
      !parseFirmwareVersion(current, currentParts)) return false;
  for (int i = 0; i < 3; ++i) {
    if (latestParts[i] != currentParts[i]) return latestParts[i] > currentParts[i];
  }
  return false;
}

static OtaResult checkAndInstallFirmwareUpdate(String* checkedVersion = nullptr) {
  g_otaFailReason = "";
  String latestVersion;
  String firmwareUrl;
  {
    // Cialo odpowiedzi jest zwalniane przed pobieraniem binarki (oszczednosc sterty).
    String body;
    if (!fetchReleaseBody("OTA", "epaper-dashboard-ota", body)) return OtaResult::FAILED;

    StaticJsonDocument<256> filter;
    filter["tag_name"] = true;
    filter["assets"][0]["name"] = true;
    filter["assets"][0]["browser_download_url"] = true;
    StaticJsonDocument<1536> release;
    const DeserializationError jsonError =
      deserializeJson(release, body, DeserializationOption::Filter(filter));
    if (jsonError != DeserializationError::Ok) {
      Serial.printf("OTA: blad JSON GitHub: %s\n", jsonError.c_str());
      g_otaFailReason = "json";
      return OtaResult::FAILED;
    }

    latestVersion = release["tag_name"] | "";
    uint32_t latestParts[3];
    if (!parseFirmwareVersion(latestVersion, latestParts)) {
      Serial.printf("OTA: nieprawidlowy tag wydania: '%s'\n", latestVersion.c_str());
      g_otaFailReason = "tag";
      return OtaResult::FAILED;
    }
    if (checkedVersion != nullptr) *checkedVersion = latestVersion;

    if (!isNewerFirmware(latestVersion, FIRMWARE_VERSION)) {
      Serial.printf("OTA: firmware aktualny (%s)\n", FIRMWARE_VERSION);
      return OtaResult::NO_UPDATE;
    }

    for (JsonObject asset : release["assets"].as<JsonArray>()) {
      if (asset["name"] == RELEASE_ASSET_NAME) {
        firmwareUrl = asset["browser_download_url"] | "";
        break;
      }
    }
  }
  if (firmwareUrl.isEmpty() ||
      !firmwareUrl.startsWith("https://github.com/rafalantas/epaper-dashboard/releases/")) {
    Serial.println("OTA: brak prawidlowej binarki w najnowszym wydaniu");
    g_otaFailReason = "brak pliku";
    return OtaResult::FAILED;
  }

  Serial.printf("OTA: aktualizacja %s -> %s\n", FIRMWARE_VERSION, latestVersion.c_str());
  WiFiClientSecure secureClient;
  secureClient.setCACert(GITHUB_OTA_ROOTS);
  // Jedno ponowienie pobierania binarki: chwilowy blad sieci nie powinien
  // odkladac aktualizacji o kolejne godziny.
  for (int attempt = 1; attempt <= 2; ++attempt) {
    HTTPUpdate updater(90000);
    updater.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    // Let setup() save the discovered version before restarting.
    updater.rebootOnUpdate(false);
    const auto result = updater.update(secureClient, firmwareUrl, FIRMWARE_VERSION);
    if (result == HTTP_UPDATE_OK) break;
    if (result == HTTP_UPDATE_FAILED) {
      Serial.printf("OTA: niepowodzenie (proba %d): %s\n", attempt,
        updater.getLastErrorString().c_str());
      g_otaFailReason = String("pobier e") + updater.getLastError();
    } else {
      Serial.printf("OTA: nieoczekiwany wynik instalacji: %d\n", (int)result);
      g_otaFailReason = "wynik";
      return OtaResult::FAILED;
    }
    if (attempt == 2) return OtaResult::FAILED;
    delay(3000);
  }

  // On success HTTPUpdate may restart the ESP32. No e-paper update is performed.
  return OtaResult::UPDATED;
}
