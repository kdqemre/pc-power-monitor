#pragma once

#include <json-glib/json-glib.h>

#include <cstdint>
#include <optional>
#include <string>

namespace pcpower {

struct JsonDoc {
    JsonParser* parser = nullptr;
    JsonDoc() = default;
    ~JsonDoc();
    JsonDoc(const JsonDoc&) = delete;
    JsonDoc& operator=(const JsonDoc&) = delete;
    JsonDoc(JsonDoc&& other) noexcept;
    JsonDoc& operator=(JsonDoc&& other) noexcept;

    static std::optional<JsonDoc> parse(const std::string& text, std::string* error = nullptr);
    JsonNode* root() const;
    JsonObject* root_object() const;
};

bool json_has(JsonObject* object, const char* key);
bool json_is_null(JsonObject* object, const char* key);
double json_double(JsonObject* object, const char* key, double fallback = 0.0);
int64_t json_int(JsonObject* object, const char* key, int64_t fallback = 0);
bool json_bool(JsonObject* object, const char* key, bool fallback = false);
std::string json_string(JsonObject* object, const char* key, const std::string& fallback = {});
JsonObject* json_object(JsonObject* object, const char* key);
JsonArray* json_array(JsonObject* object, const char* key);

}  // namespace pcpower
