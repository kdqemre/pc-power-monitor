#include "metrics.hpp"

#include <cmath>

#include <json-glib/json-glib.h>

#include "common.hpp"
#include "json_util.hpp"

namespace pcpower {

namespace {

void add_nullable_double(JsonBuilder* builder, const std::optional<double>& value) {
    if (value.has_value()) {
        json_builder_add_double_value(builder, *value);
    } else {
        json_builder_add_null_value(builder);
    }
}

void add_nullable_string(JsonBuilder* builder, const std::optional<std::string>& value) {
    if (value.has_value()) {
        json_builder_add_string_value(builder, value->c_str());
    } else {
        json_builder_add_null_value(builder);
    }
}

void add_period(JsonBuilder* builder, const PeriodTotal& period) {
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "label");
    json_builder_add_string_value(builder, period.label.c_str());
    json_builder_set_member_name(builder, "kwh");
    json_builder_add_double_value(builder, period.kwh);
    json_builder_set_member_name(builder, "cost");
    add_nullable_double(builder, period.cost);
    json_builder_set_member_name(builder, "avg_w");
    json_builder_add_double_value(builder, period.avg_w);
    json_builder_set_member_name(builder, "peak_w");
    json_builder_add_double_value(builder, period.peak_w);
    json_builder_set_member_name(builder, "duration_s");
    json_builder_add_double_value(builder, period.duration_s);
    json_builder_set_member_name(builder, "start");
    json_builder_add_int_value(builder, period.start);
    json_builder_set_member_name(builder, "end");
    json_builder_add_int_value(builder, period.end);
    json_builder_set_member_name(builder, "tariff_try_per_kwh");
    json_builder_add_double_value(builder, period.tariff);
    json_builder_end_object(builder);
}

std::optional<double> opt_double(JsonObject* object, const char* key) {
    if (!json_has(object, key) || json_is_null(object, key)) return std::nullopt;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return std::nullopt;
    const GType type = json_node_get_value_type(node);
    if (type != G_TYPE_INT64 && type != G_TYPE_DOUBLE) return std::nullopt;
    const double value = json_double(object, key, NAN);
    return std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
}

std::optional<std::string> opt_string(JsonObject* object, const char* key) {
    if (!json_has(object, key) || json_is_null(object, key)) return std::nullopt;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return std::nullopt;
    if (json_node_get_value_type(node) != G_TYPE_STRING) return std::nullopt;
    return json_string(object, key);
}

PeriodTotal parse_period(JsonObject* object, const PeriodTotal& fallback = PeriodTotal{}) {
    PeriodTotal period = fallback;
    if (object == nullptr) return period;
    period.label = json_string(object, "label", period.label);
    period.kwh = json_double(object, "kwh", period.kwh);
    period.cost = opt_double(object, "cost");
    period.avg_w = json_double(object, "avg_w", period.avg_w);
    period.peak_w = json_double(object, "peak_w", period.peak_w);
    period.duration_s = json_double(object, "duration_s", period.duration_s);
    period.start = json_int(object, "start", period.start);
    period.end = json_int(object, "end", period.end);
    period.tariff = json_double(object, "tariff_try_per_kwh", period.tariff);
    return period;
}

}  // namespace

Live build_live(const Sample& sample) {
    Live live;
    live.total_w = std::max(0.0, sample.total_w);
    live.components.reserve(sample.components.size());
    for (const auto& source : sample.components) {
        Component component = source;
        component.w = std::max(0.0, component.w);
        component.share = live.total_w > 0.0 ? component.w / live.total_w : 0.0;
        live.components.push_back(component);
    }
    for (const auto& component : live.components) {
        if (component.source == "measured") {
            live.measured_w += component.w;
        } else {
            live.estimated_w += component.w;
        }
    }
    live.cpu_temp_c = sample.cpu_temp_c;
    live.gpu_temp_c = sample.gpu_temp_c;
    live.gpu_util_pct = sample.gpu_util_pct;
    if (!sample.gpu_name.empty()) live.gpu_name = sample.gpu_name;
    live.cpu_source = sample.cpu_source;
    live.gpu_source = sample.gpu_source;
    live.cpu_util_pct = sample.cpu_util_pct;
    live.mem_util_pct = sample.mem_util_pct;
    live.timestamp = sample.ts;
    return live;
}

PeriodTotals compute_totals(PowerStorage& storage, int64_t now_ts, double tariff) {
    const PeriodBounds bounds = period_bounds(now_ts);
    tariff = std::max(0.0, tariff);
    PeriodTotals totals;
    auto fill = [&](const PeriodBound& bound, PeriodTotal& target) {
        const Aggregate agg = storage.aggregate(bound.start, bound.end);
        target.label = bound.label;
        target.kwh = agg.kwh;
        target.cost = tariff > 0.0 ? std::optional<double>(agg.kwh * tariff) : std::nullopt;
        target.avg_w = agg.avg_w;
        target.peak_w = agg.peak_w;
        target.duration_s = agg.duration_s;
        target.start = bound.start;
        target.end = bound.end;
        target.tariff = tariff;
    };
    fill(bounds.today, totals.today);
    fill(bounds.week, totals.week);
    fill(bounds.month, totals.month);
    return totals;
}

State build_state(const Sample& sample, const Config& config, const PeriodTotals& totals,
                  const Charts& charts, double now_ts) {
    State state;
    state.version = 1;
    state.generated_at = now_ts;
    state.live = build_live(sample);
    state.totals = totals;
    state.charts = charts;
    state.system.tariff = std::max(0.0, config.tariff_try_per_kwh);
    state.system.currency = "TRY";
    state.system.panel_show_watts = config.panel_show_watts;
    state.system.cpu_measured = sample.cpu_source == "measured";
    state.system.gpu_measured = sample.gpu_source == "measured";
    state.system.cpu_source = sample.cpu_source;
    state.system.gpu_source = sample.gpu_source;
    state.system.dimm_count = sample.dimm_count;
    state.system.dimm_source = sample.dimm_source;
    state.system.nvme_count = sample.nvme_count;
    if (!sample.gpu_name.empty()) state.system.gpu_name = sample.gpu_name;
    return state;
}

std::string state_to_json(const State& state) {
    JsonBuilder* builder = json_builder_new();
    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "version");
    json_builder_add_int_value(builder, state.version);
    json_builder_set_member_name(builder, "generated_at");
    json_builder_add_double_value(builder, state.generated_at);

    json_builder_set_member_name(builder, "live");
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "total_w");
    json_builder_add_double_value(builder, state.live.total_w);
    json_builder_set_member_name(builder, "measured_w");
    json_builder_add_double_value(builder, state.live.measured_w);
    json_builder_set_member_name(builder, "estimated_w");
    json_builder_add_double_value(builder, state.live.estimated_w);
    json_builder_set_member_name(builder, "components");
    json_builder_begin_array(builder);
    for (const auto& component : state.live.components) {
        json_builder_begin_object(builder);
        json_builder_set_member_name(builder, "id");
        json_builder_add_string_value(builder, component.id.c_str());
        json_builder_set_member_name(builder, "name");
        json_builder_add_string_value(builder, component.name.c_str());
        json_builder_set_member_name(builder, "w");
        json_builder_add_double_value(builder, component.w);
        json_builder_set_member_name(builder, "share");
        json_builder_add_double_value(builder, component.share);
        json_builder_set_member_name(builder, "source");
        json_builder_add_string_value(builder, component.source.c_str());
        json_builder_set_member_name(builder, "detail");
        json_builder_add_string_value(builder, component.detail.c_str());
        json_builder_end_object(builder);
    }
    json_builder_end_array(builder);
    json_builder_set_member_name(builder, "cpu_temp_c");
    add_nullable_double(builder, state.live.cpu_temp_c);
    json_builder_set_member_name(builder, "gpu_temp_c");
    add_nullable_double(builder, state.live.gpu_temp_c);
    json_builder_set_member_name(builder, "gpu_name");
    add_nullable_string(builder, state.live.gpu_name);
    json_builder_set_member_name(builder, "cpu_util_pct");
    json_builder_add_double_value(builder, state.live.cpu_util_pct);
    json_builder_set_member_name(builder, "gpu_util_pct");
    add_nullable_double(builder, state.live.gpu_util_pct);
    json_builder_set_member_name(builder, "mem_util_pct");
    json_builder_add_double_value(builder, state.live.mem_util_pct);
    json_builder_set_member_name(builder, "cpu_source");
    json_builder_add_string_value(builder, state.live.cpu_source.c_str());
    json_builder_set_member_name(builder, "gpu_source");
    json_builder_add_string_value(builder, state.live.gpu_source.c_str());
    json_builder_set_member_name(builder, "timestamp");
    json_builder_add_double_value(builder, state.live.timestamp);
    json_builder_end_object(builder);

    json_builder_set_member_name(builder, "totals");
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "today");
    add_period(builder, state.totals.today);
    json_builder_set_member_name(builder, "week");
    add_period(builder, state.totals.week);
    json_builder_set_member_name(builder, "month");
    add_period(builder, state.totals.month);
    json_builder_end_object(builder);

    json_builder_set_member_name(builder, "charts");
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "hours");
    json_builder_begin_array(builder);
    for (const auto& hour : state.charts.hours) {
        json_builder_begin_object(builder);
        json_builder_set_member_name(builder, "label");
        json_builder_add_string_value(builder, hour.label.c_str());
        json_builder_set_member_name(builder, "hour");
        json_builder_add_int_value(builder, hour.hour);
        json_builder_set_member_name(builder, "avg_w");
        json_builder_add_double_value(builder, hour.avg_w);
        json_builder_set_member_name(builder, "kwh");
        json_builder_add_double_value(builder, hour.kwh);
        json_builder_set_member_name(builder, "is_current");
        json_builder_add_boolean_value(builder, hour.is_current);
        json_builder_end_object(builder);
    }
    json_builder_end_array(builder);
    json_builder_set_member_name(builder, "days");
    json_builder_begin_array(builder);
    for (const auto& day : state.charts.days) {
        json_builder_begin_object(builder);
        json_builder_set_member_name(builder, "date");
        json_builder_add_string_value(builder, day.date.c_str());
        json_builder_set_member_name(builder, "label");
        json_builder_add_string_value(builder, day.label.c_str());
        json_builder_set_member_name(builder, "day");
        json_builder_add_int_value(builder, day.day);
        json_builder_set_member_name(builder, "weekday");
        json_builder_add_string_value(builder, day.weekday.c_str());
        json_builder_set_member_name(builder, "kwh");
        json_builder_add_double_value(builder, day.kwh);
        json_builder_set_member_name(builder, "avg_w");
        json_builder_add_double_value(builder, day.avg_w);
        json_builder_set_member_name(builder, "is_today");
        json_builder_add_boolean_value(builder, day.is_today);
        json_builder_end_object(builder);
    }
    json_builder_end_array(builder);
    json_builder_end_object(builder);

    json_builder_set_member_name(builder, "system");
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "tariff_try_per_kwh");
    json_builder_add_double_value(builder, state.system.tariff);
    json_builder_set_member_name(builder, "currency");
    json_builder_add_string_value(builder, state.system.currency.c_str());
    json_builder_set_member_name(builder, "panel_show_watts");
    json_builder_add_boolean_value(builder, state.system.panel_show_watts);
    json_builder_set_member_name(builder, "cpu_measured");
    json_builder_add_boolean_value(builder, state.system.cpu_measured);
    json_builder_set_member_name(builder, "gpu_measured");
    json_builder_add_boolean_value(builder, state.system.gpu_measured);
    json_builder_set_member_name(builder, "cpu_source");
    json_builder_add_string_value(builder, state.system.cpu_source.c_str());
    json_builder_set_member_name(builder, "gpu_source");
    json_builder_add_string_value(builder, state.system.gpu_source.c_str());
    json_builder_set_member_name(builder, "dimm_count");
    json_builder_add_int_value(builder, state.system.dimm_count);
    json_builder_set_member_name(builder, "dimm_source");
    json_builder_add_string_value(builder, state.system.dimm_source.c_str());
    json_builder_set_member_name(builder, "nvme_count");
    json_builder_add_int_value(builder, state.system.nvme_count);
    json_builder_set_member_name(builder, "gpu_name");
    add_nullable_string(builder, state.system.gpu_name);
    json_builder_end_object(builder);

    json_builder_end_object(builder);

    JsonNode* root = json_builder_get_root(builder);
    JsonGenerator* generator = json_generator_new();
    json_generator_set_root(generator, root);
    json_generator_set_pretty(generator, FALSE);
    gchar* data = json_generator_to_data(generator, nullptr);
    std::string output = data != nullptr ? data : "";
    g_free(data);
    g_object_unref(generator);
    json_node_unref(root);
    g_object_unref(builder);
    return output;
}

std::optional<State> state_from_json(const std::string& text, std::string* error) {
    auto doc = JsonDoc::parse(text, error);
    if (!doc) return std::nullopt;
    JsonObject* root = doc->root_object();
    if (root == nullptr) {
        if (error != nullptr) *error = "Kök JSON nesnesi değil";
        return std::nullopt;
    }
    State state;
    state.version = static_cast<int>(json_int(root, "version", 1));
    state.generated_at = json_double(root, "generated_at", 0.0);

    if (JsonObject* live = json_object(root, "live")) {
        state.live.total_w = json_double(live, "total_w", 0.0);
        state.live.measured_w = json_double(live, "measured_w", 0.0);
        state.live.estimated_w = json_double(live, "estimated_w", 0.0);
        if (JsonArray* components = json_array(live, "components")) {
            const guint count = json_array_get_length(components);
            for (guint i = 0; i < count; ++i) {
                JsonNode* node = json_array_get_element(components, i);
                if (node == nullptr || !JSON_NODE_HOLDS_OBJECT(node)) continue;
                JsonObject* object = json_node_get_object(node);
                Component component;
                component.id = json_string(object, "id");
                component.name = json_string(object, "name", component.id);
                component.w = json_double(object, "w", 0.0);
                component.share = json_double(object, "share", 0.0);
                component.source = json_string(object, "source", "estimated");
                component.detail = json_string(object, "detail");
                state.live.components.push_back(component);
            }
        }
        state.live.cpu_temp_c = opt_double(live, "cpu_temp_c");
        state.live.gpu_temp_c = opt_double(live, "gpu_temp_c");
        state.live.gpu_name = opt_string(live, "gpu_name");
        state.live.cpu_util_pct = json_double(live, "cpu_util_pct", 0.0);
        state.live.gpu_util_pct = opt_double(live, "gpu_util_pct");
        state.live.mem_util_pct = json_double(live, "mem_util_pct", 0.0);
        state.live.cpu_source = json_string(live, "cpu_source", "estimated");
        state.live.gpu_source = json_string(live, "gpu_source", "unavailable");
        state.live.timestamp = json_double(live, "timestamp", 0.0);
    }

    if (JsonObject* totals = json_object(root, "totals")) {
        state.totals.today = parse_period(json_object(totals, "today"));
        state.totals.week = parse_period(json_object(totals, "week"));
        state.totals.month = parse_period(json_object(totals, "month"));
    }

    if (JsonObject* charts = json_object(root, "charts")) {
        if (JsonArray* hours = json_array(charts, "hours")) {
            const guint count = json_array_get_length(hours);
            for (guint i = 0; i < count; ++i) {
                JsonNode* node = json_array_get_element(hours, i);
                if (node == nullptr || !JSON_NODE_HOLDS_OBJECT(node)) continue;
                JsonObject* object = json_node_get_object(node);
                HourBucket hour;
                hour.label = json_string(object, "label");
                hour.hour = static_cast<int>(json_int(object, "hour", 0));
                hour.avg_w = json_double(object, "avg_w", 0.0);
                hour.kwh = json_double(object, "kwh", 0.0);
                hour.is_current = json_bool(object, "is_current", false);
                state.charts.hours.push_back(hour);
            }
        }
        if (JsonArray* days = json_array(charts, "days")) {
            const guint count = json_array_get_length(days);
            for (guint i = 0; i < count; ++i) {
                JsonNode* node = json_array_get_element(days, i);
                if (node == nullptr || !JSON_NODE_HOLDS_OBJECT(node)) continue;
                JsonObject* object = json_node_get_object(node);
                DayBucket day;
                day.date = json_string(object, "date");
                day.label = json_string(object, "label");
                day.day = static_cast<int>(json_int(object, "day", 0));
                day.weekday = json_string(object, "weekday");
                day.kwh = json_double(object, "kwh", 0.0);
                day.avg_w = json_double(object, "avg_w", 0.0);
                day.is_today = json_bool(object, "is_today", false);
                state.charts.days.push_back(day);
            }
        }
    }

    if (JsonObject* system = json_object(root, "system")) {
        state.system.tariff = json_double(system, "tariff_try_per_kwh", 0.0);
        state.system.currency = json_string(system, "currency", "TRY");
        state.system.panel_show_watts = json_bool(system, "panel_show_watts", true);
        state.system.cpu_measured = json_bool(system, "cpu_measured", false);
        state.system.gpu_measured = json_bool(system, "gpu_measured", false);
        state.system.cpu_source = json_string(system, "cpu_source");
        state.system.gpu_source = json_string(system, "gpu_source");
        state.system.dimm_count = static_cast<int>(json_int(system, "dimm_count", 0));
        state.system.dimm_source = json_string(system, "dimm_source");
        state.system.nvme_count = static_cast<int>(json_int(system, "nvme_count", 0));
        state.system.gpu_name = opt_string(system, "gpu_name");
    }
    return state;
}

}  // namespace pcpower
