#include "json_util.hpp"

#include <cmath>
#include <cstdlib>

namespace pcpower {

JsonDoc::~JsonDoc() {
    if (parser != nullptr) g_object_unref(parser);
}

JsonDoc::JsonDoc(JsonDoc&& other) noexcept : parser(other.parser) { other.parser = nullptr; }

JsonDoc& JsonDoc::operator=(JsonDoc&& other) noexcept {
    if (this != &other) {
        if (parser != nullptr) g_object_unref(parser);
        parser = other.parser;
        other.parser = nullptr;
    }
    return *this;
}

std::optional<JsonDoc> JsonDoc::parse(const std::string& text, std::string* error) {
    JsonParser* parser = json_parser_new();
    GError* err = nullptr;
    if (!json_parser_load_from_data(parser, text.data(), static_cast<gssize>(text.size()), &err)) {
        if (error != nullptr) {
            *error = err != nullptr ? err->message : "JSON okunamadı";
        }
        if (err != nullptr) g_error_free(err);
        g_object_unref(parser);
        return std::nullopt;
    }
    JsonDoc doc;
    doc.parser = parser;
    return doc;
}

JsonNode* JsonDoc::root() const { return parser != nullptr ? json_parser_get_root(parser) : nullptr; }

JsonObject* JsonDoc::root_object() const {
    JsonNode* node = root();
    if (node == nullptr || !JSON_NODE_HOLDS_OBJECT(node)) return nullptr;
    return json_node_get_object(node);
}

bool json_has(JsonObject* object, const char* key) {
    return object != nullptr && json_object_has_member(object, key);
}

bool json_is_null(JsonObject* object, const char* key) {
    if (!json_has(object, key)) return true;
    JsonNode* node = json_object_get_member(object, key);
    return node == nullptr || JSON_NODE_HOLDS_NULL(node);
}

double json_double(JsonObject* object, const char* key, double fallback) {
    if (object == nullptr || !json_object_has_member(object, key)) return fallback;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return fallback;
    const GType type = json_node_get_value_type(node);
    if (type == G_TYPE_INT64) return static_cast<double>(json_node_get_int(node));
    if (type == G_TYPE_DOUBLE) {
        const double value = json_node_get_double(node);
        return std::isfinite(value) ? value : fallback;
    }
    if (type == G_TYPE_BOOLEAN) return json_node_get_boolean(node) ? 1.0 : 0.0;
    if (type == G_TYPE_STRING) {
        const gchar* text = json_node_get_string(node);
        if (text == nullptr) return fallback;
        char* end = nullptr;
        const double value = std::strtod(text, &end);
        return end != text && std::isfinite(value) ? value : fallback;
    }
    return fallback;
}

int64_t json_int(JsonObject* object, const char* key, int64_t fallback) {
    if (object == nullptr || !json_object_has_member(object, key)) return fallback;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return fallback;
    const GType type = json_node_get_value_type(node);
    if (type == G_TYPE_INT64) return json_node_get_int(node);
    if (type == G_TYPE_DOUBLE) return static_cast<int64_t>(json_node_get_double(node));
    if (type == G_TYPE_STRING) {
        const gchar* text = json_node_get_string(node);
        if (text == nullptr) return fallback;
        char* end = nullptr;
        const long long value = std::strtoll(text, &end, 10);
        return end != text ? static_cast<int64_t>(value) : fallback;
    }
    return fallback;
}

bool json_bool(JsonObject* object, const char* key, bool fallback) {
    if (object == nullptr || !json_object_has_member(object, key)) return fallback;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return fallback;
    if (json_node_get_value_type(node) != G_TYPE_BOOLEAN) return fallback;
    return json_node_get_boolean(node);
}

std::string json_string(JsonObject* object, const char* key, const std::string& fallback) {
    if (object == nullptr || !json_object_has_member(object, key)) return fallback;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return fallback;
    if (json_node_get_value_type(node) != G_TYPE_STRING) return fallback;
    const gchar* text = json_node_get_string(node);
    return text != nullptr ? std::string(text) : fallback;
}

JsonObject* json_object(JsonObject* object, const char* key) {
    if (object == nullptr || !json_object_has_member(object, key)) return nullptr;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_OBJECT(node)) return nullptr;
    return json_node_get_object(node);
}

JsonArray* json_array(JsonObject* object, const char* key) {
    if (object == nullptr || !json_object_has_member(object, key)) return nullptr;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_ARRAY(node)) return nullptr;
    return json_node_get_array(node);
}

}  // namespace pcpower
