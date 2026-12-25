#include "indicator.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <gio/gio.h>
#include <glib-unix.h>
#include <glib.h>
#include <unistd.h>

#include "common.hpp"
#include "icon.hpp"
#include "presentation.hpp"

namespace pcpower {

namespace {

constexpr const char* kSniInterface = "org.kde.StatusNotifierItem";
constexpr const char* kSniPath = "/StatusNotifierItem";
constexpr const char* kMenuPath = "/MenuBar";
constexpr const char* kMenuInterface = "com.canonical.dbusmenu";
constexpr const char* kMenuObjectPrefix = "/MenuBar/";

const char* kSniXml = R"XML(
<node>
  <interface name="org.kde.StatusNotifierItem">
    <property name="Category" type="s" access="read"/>
    <property name="Id" type="s" access="read"/>
    <property name="Title" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="WindowId" type="i" access="read"/>
    <property name="IconThemePath" type="s" access="read"/>
    <property name="Menu" type="o" access="read"/>
    <property name="ItemIsMenu" type="b" access="read"/>
    <property name="IconName" type="s" access="read"/>
    <property name="IconPixmap" type="a(iiay)" access="read"/>
    <property name="OverlayIconName" type="s" access="read"/>
    <property name="OverlayIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionIconName" type="s" access="read"/>
    <property name="AttentionIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionMovieName" type="s" access="read"/>
    <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
    <property name="XAyatanaLabel" type="s" access="read"/>
    <property name="XAyatanaLabelGuide" type="s" access="read"/>
    <property name="XAyatanaOrderingIndex" type="u" access="read"/>
    <property name="IconAccessibleDesc" type="s" access="read"/>
    <property name="AttentionAccessibleDesc" type="s" access="read"/>
    <method name="ContextMenu"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
    <method name="Activate"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
    <method name="SecondaryActivate"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
    <method name="Scroll"><arg name="delta" type="i" direction="in"/><arg name="orientation" type="s" direction="in"/></method>
    <method name="XAyatanaSecondaryActivate"><arg name="timestamp" type="u" direction="in"/></method>
    <method name="ProvideXdgActivationToken"><arg name="token" type="s" direction="in"/></method>
  </interface>
</node>
)XML";

const char* kMenuXml = R"XML(
<node>
  <interface name="com.canonical.dbusmenu">
    <property name="Version" type="u" access="read"/>
    <property name="TextDirection" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="IconThemePath" type="as" access="read"/>
    <method name="GetLayout">
      <arg type="i" name="parentId" direction="in"/>
      <arg type="i" name="recursionDepth" direction="in"/>
      <arg type="as" name="propertyNames" direction="in"/>
      <arg type="u" name="revision" direction="out"/>
      <arg type="(ia{sv}av)" name="layout" direction="out"/>
    </method>
    <method name="GetGroupProperties">
      <arg type="ai" name="ids" direction="in"/>
      <arg type="as" name="propertyNames" direction="in"/>
      <arg type="a(ia{sv})" name="properties" direction="out"/>
    </method>
    <method name="GetProperty">
      <arg type="i" name="id" direction="in"/>
      <arg type="s" name="name" direction="in"/>
      <arg type="v" name="value" direction="out"/>
    </method>
    <method name="Event">
      <arg type="i" name="id" direction="in"/>
      <arg type="s" name="eventId" direction="in"/>
      <arg type="v" name="data" direction="in"/>
      <arg type="u" name="timestamp" direction="in"/>
    </method>
    <method name="EventGroup">
      <arg type="a(isvu)" name="events" direction="in"/>
      <arg type="ai" name="idErrors" direction="out"/>
    </method>
    <method name="AboutToShow">
      <arg type="i" name="id" direction="in"/>
      <arg type="b" name="needUpdate" direction="out"/>
    </method>
    <method name="AboutToShowGroup">
      <arg type="ai" name="ids" direction="in"/>
      <arg type="ai" name="updatesNeeded" direction="out"/>
      <arg type="ai" name="idErrors" direction="out"/>
    </method>
  </interface>
</node>
)XML";

GVariant* empty_pixmaps() {
    return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("(iiay)"), nullptr, 0));
}

GVariant* empty_strv() {
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("as"));
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

GVariant* empty_int_array() {
    return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE_INT32, nullptr, 0));
}

void prop_string(GVariantBuilder* builder, const char* key, const std::string& value) {
    g_variant_builder_add(builder, "{sv}", key, g_variant_new_string(value.c_str()));
}

void prop_bool(GVariantBuilder* builder, const char* key, bool value) {
    g_variant_builder_add(builder, "{sv}", key, g_variant_new_boolean(value ? TRUE : FALSE));
}

}  // namespace

struct Indicator::Impl {
    std::function<void(bool)> on_open;
    std::function<void()> on_quit;

    GDBusConnection* bus = nullptr;
    std::string bus_name;
    guint name_id = 0;
    guint watcher_id = 0;
    guint sni_registration = 0;
    guint menu_registration = 0;
    GDBusNodeInfo* sni_node = nullptr;
    GDBusNodeInfo* menu_node = nullptr;
    GDBusInterfaceVTable sni_vtable{};
    GDBusInterfaceVTable menu_vtable{};
    bool started = false;
    bool name_acquired = false;
    std::string watcher_owner;
    std::string registered_owner;

    std::string label;
    std::string tooltip_title = "PC Güç İzleme";
    std::string tooltip_desc = "Veri bekleniyor…";
    GVariant* icon_pixmaps = nullptr;

    std::vector<MenuRow> rows;
    uint32_t revision = 1;

    Impl(std::function<void(bool)> open, std::function<void()> quit)
        : on_open(std::move(open)), on_quit(std::move(quit)) {}

    ~Impl() {
        stop();
        if (icon_pixmaps != nullptr) g_variant_unref(icon_pixmaps);
        if (sni_node != nullptr) g_dbus_node_info_unref(sni_node);
        if (menu_node != nullptr) g_dbus_node_info_unref(menu_node);
        if (bus != nullptr) g_object_unref(bus);
    }

    GVariant* make_tooltip() const {
        return g_variant_new("(s@a(iiay)ss)", "", empty_pixmaps(), tooltip_title.c_str(),
                             tooltip_desc.c_str());
    }

    GVariant* make_icon_pixmaps() {
        GVariantBuilder builder;
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a(iiay)"));
        for (const auto& pixmap : bolt_pixmaps()) {
            GVariant* bytes = g_variant_new_fixed_array(
                G_VARIANT_TYPE_BYTE, pixmap.argb.data(), pixmap.argb.size(), 1);
            g_variant_builder_add(&builder, "(ii@ay)", pixmap.width, pixmap.height, bytes);
        }
        return g_variant_ref_sink(g_variant_builder_end(&builder));
    }

    GVariant* item_props(const MenuRow& row) const {
        GVariantBuilder props;
        g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
        if (row.separator) {
            prop_string(&props, "type", "separator");
        } else {
            prop_string(&props, "label", row.label);
            prop_bool(&props, "enabled", true);
            prop_bool(&props, "visible", true);
            prop_string(&props, "type", "standard");
            if (!row.icon.empty()) prop_string(&props, "icon-name", row.icon);
        }
        return g_variant_ref_sink(g_variant_builder_end(&props));
    }

    GVariant* root_props() const {
        GVariantBuilder props;
        g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
        prop_string(&props, "children-display", "submenu");
        return g_variant_ref_sink(g_variant_builder_end(&props));
    }

    GVariant* item_layout(const MenuRow& row, int id) const {
        GVariant* props = item_props(row);
        GVariantBuilder children;
        g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
        GVariant* empty_children = g_variant_builder_end(&children);
        return g_variant_new("(i@a{sv}@av)", id, props, empty_children);
    }

    GVariant* root_layout() const {
        GVariant* props = root_props();
        GVariantBuilder children;
        g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
        for (size_t i = 0; i < rows.size(); ++i) {
            GVariant* child = item_layout(rows[i], static_cast<int>(i + 1));
            // "av" dizisinin eleman tipi "v"dir; çocuk (ia{sv}av) bu yüzden
            // bir variant içine sarılmalıdır.
            GVariant* wrapped = g_variant_ref_sink(g_variant_new_variant(child));
            g_variant_builder_add_value(&children, wrapped);
            g_variant_unref(wrapped);
        }
        GVariant* children_array = g_variant_builder_end(&children);
        return g_variant_new("(i@a{sv}@av)", 0, props, children_array);
    }

    void emit(const char* object_path, const char* interface_name, const char* signal_name,
              GVariant* parameters) {
        if (bus == nullptr) return;
        GError* error = nullptr;
        g_dbus_connection_emit_signal(bus, nullptr, object_path, interface_name, signal_name,
                                      parameters, &error);
        if (error != nullptr) {
            log_warn(std::string("D-Bus sinyali yayılamadı: ") + error->message);
            g_error_free(error);
        }
        if (parameters != nullptr) g_variant_unref(g_variant_ref_sink(parameters));
    }

    void emit_properties_changed(GVariantBuilder* changed) {
        GVariant* changed_variant = g_variant_ref_sink(g_variant_builder_end(changed));
        GVariant* params = g_variant_new("(s@a{sv}@as)", kSniInterface, changed_variant, empty_strv());
        emit(kSniPath, "org.freedesktop.DBus.Properties", "PropertiesChanged", params);
    }

    void emit_layout_updated() {
        emit(kMenuPath, kMenuInterface, "LayoutUpdated", g_variant_new("(ui)", revision, 0));
    }

    void emit_items_updated(std::vector<std::pair<int, std::string>>& updates) {
        if (updates.empty()) return;
        GVariantBuilder updated;
        g_variant_builder_init(&updated, G_VARIANT_TYPE("a(ia{sv})"));
        for (const auto& [id, label_value] : updates) {
            GVariantBuilder props;
            g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
            prop_string(&props, "label", label_value);
            GVariant* props_variant = g_variant_builder_end(&props);
            g_variant_builder_add(&updated, "(i@a{sv})", id, props_variant);
        }
        GVariantBuilder removed;
        g_variant_builder_init(&removed, G_VARIANT_TYPE("a(ias)"));
        GVariant* removed_variant = g_variant_builder_end(&removed);
        GVariant* params = g_variant_new("(@a(ia{sv})@a(ias))",
                                         g_variant_builder_end(&updated), removed_variant);
        emit(kMenuPath, kMenuInterface, "ItemsPropertiesUpdated", params);
    }

    // ---------------------------------------------------------------- SNI özellikleri
    GVariant* sni_property(const char* name) {
        const std::string prop = name;
        if (prop == "Category") return g_variant_ref_sink(g_variant_new_string("Hardware"));
        if (prop == "Id") return g_variant_ref_sink(g_variant_new_string("pc-power-monitor"));
        if (prop == "Title") return g_variant_ref_sink(g_variant_new_string("PC Güç İzleme"));
        if (prop == "Status") return g_variant_ref_sink(g_variant_new_string("Active"));
        if (prop == "WindowId") return g_variant_ref_sink(g_variant_new_int32(0));
        if (prop == "IconThemePath") return g_variant_ref_sink(g_variant_new_string(""));
        if (prop == "Menu") return g_variant_ref_sink(g_variant_new_object_path(kMenuPath));
        if (prop == "ItemIsMenu") return g_variant_ref_sink(g_variant_new_boolean(FALSE));
        if (prop == "IconName") return g_variant_ref_sink(g_variant_new_string(""));
        if (prop == "IconPixmap") {
            return icon_pixmaps != nullptr ? g_variant_ref(icon_pixmaps) : empty_pixmaps();
        }
        if (prop == "OverlayIconName" || prop == "AttentionIconName" || prop == "AttentionMovieName" ||
            prop == "AttentionAccessibleDesc") {
            return g_variant_ref_sink(g_variant_new_string(""));
        }
        if (prop == "OverlayIconPixmap" || prop == "AttentionIconPixmap") return empty_pixmaps();
        if (prop == "ToolTip") return g_variant_ref_sink(make_tooltip());
        if (prop == "XAyatanaLabel") return g_variant_ref_sink(g_variant_new_string(label.c_str()));
        if (prop == "XAyatanaLabelGuide") return g_variant_ref_sink(g_variant_new_string(" 000 W"));
        if (prop == "XAyatanaOrderingIndex") return g_variant_ref_sink(g_variant_new_uint32(0));
        if (prop == "IconAccessibleDesc") {
            return g_variant_ref_sink(g_variant_new_string("PC Güç İzleme"));
        }
        return nullptr;
    }

    GVariant* menu_property(const char* name) {
        const std::string prop = name;
        if (prop == "Version") return g_variant_ref_sink(g_variant_new_uint32(3));
        if (prop == "TextDirection") return g_variant_ref_sink(g_variant_new_string("ltr"));
        if (prop == "Status") return g_variant_ref_sink(g_variant_new_string("normal"));
        if (prop == "IconThemePath") return empty_strv();
        return nullptr;
    }

    // ---------------------------------------------------------------- eylem
    void dispatch_action(const std::string& action) {
        if (action == kActionQuit) {
            if (on_quit) on_quit();
        } else if (action == kActionSettings) {
            if (on_open) on_open(true);
        } else {
            if (on_open) on_open(false);
        }
    }

    // ---------------------------------------------------------------- watcher
    void try_register() {
        if (!started || !name_acquired || watcher_owner.empty() || bus == nullptr) return;
        if (registered_owner == watcher_owner) return;
        registered_owner = watcher_owner;
        g_dbus_connection_call(
            bus, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem",
            g_variant_new("(s)", bus_name.c_str()), nullptr, G_DBUS_CALL_FLAGS_NONE, 2000, nullptr,
            on_register_reply, this);
    }

    static void on_register_reply(GObject* source, GAsyncResult* result, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        GError* error = nullptr;
        GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
        if (reply == nullptr) {
            log_warn(std::string("StatusNotifierWatcher kaydı reddedildi: ") +
                     (error != nullptr ? error->message : "bilinmeyen hata"));
            if (error != nullptr) g_error_free(error);
            self->registered_owner.clear();
            return;
        }
        g_variant_unref(reply);
        log_info("Üst çubuk simgesi kaydedildi: " + self->bus_name);
    }

    static void on_name_acquired(GDBusConnection*, const gchar*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        self->name_acquired = true;
        self->try_register();
    }

    static void on_name_lost(GDBusConnection*, const gchar* name, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        self->name_acquired = false;
        log_warn(std::string("D-Bus servis adı alınamadı: ") + (name != nullptr ? name : ""));
    }

    static void on_watcher_appeared(GDBusConnection*, const gchar*, const gchar* name_owner,
                                    gpointer data) {
        auto* self = static_cast<Impl*>(data);
        self->watcher_owner = name_owner != nullptr ? name_owner : "";
        self->registered_owner.clear();
        self->try_register();
    }

    static void on_watcher_vanished(GDBusConnection*, const gchar*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        self->watcher_owner.clear();
        self->registered_owner.clear();
    }

    // ---------------------------------------------------------------- SNI çağrıları
    static void on_sni_method_call(GDBusConnection* connection, const gchar* sender,
                                   const gchar* object_path, const gchar* interface_name,
                                   const gchar* method_name, GVariant* parameters,
                                   GDBusMethodInvocation* invocation, gpointer data) {
        (void)connection;
        (void)sender;
        (void)object_path;
        (void)interface_name;
        (void)parameters;
        const std::string method = method_name;
        auto* self = static_cast<Impl*>(data);
        if (method == "Activate" || method == "SecondaryActivate" ||
            method == "XAyatanaSecondaryActivate") {
            g_dbus_method_invocation_return_value(invocation, nullptr);
            if (self->on_open) self->on_open(false);
        } else if (method == "ContextMenu" || method == "Scroll" ||
                   method == "ProvideXdgActivationToken") {
            g_dbus_method_invocation_return_value(invocation, nullptr);
        } else {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.DBus.Error.UnknownMethod", method_name);
        }
    }

    static GVariant* on_sni_get_property(GDBusConnection*, const gchar*, const gchar*,
                                         const gchar*, const gchar* property_name, GError**,
                                         gpointer data) {
        auto* self = static_cast<Impl*>(data);
        return self->sni_property(property_name);
    }

    // ---------------------------------------------------------------- DBusMenu çağrıları
    static void on_menu_method_call(GDBusConnection* connection, const gchar* sender,
                                    const gchar* object_path, const gchar* interface_name,
                                    const gchar* method_name, GVariant* parameters,
                                    GDBusMethodInvocation* invocation, gpointer data) {
        (void)connection;
        (void)sender;
        (void)object_path;
        (void)interface_name;
        auto* self = static_cast<Impl*>(data);
        const std::string method = method_name;

        if (method == "GetLayout") {
            gint32 parent_id = 0;
            g_variant_get_child(parameters, 0, "i", &parent_id);
            GVariant* layout = nullptr;
            if (parent_id == 0) {
                layout = self->root_layout();
            } else if (parent_id >= 1 && static_cast<size_t>(parent_id) <= self->rows.size()) {
                layout = self->item_layout(self->rows[static_cast<size_t>(parent_id - 1)], parent_id);
            } else {
                g_dbus_method_invocation_return_dbus_error(
                    invocation, "org.freedesktop.DBus.Error.InvalidArgs", "Bilinmeyen parentId");
                return;
            }
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(u@(ia{sv}av))", self->revision, layout));
        } else if (method == "GetGroupProperties") {
            GVariant* ids_variant = g_variant_get_child_value(parameters, 0);
            GVariantIter iter;
            g_variant_iter_init(&iter, ids_variant);
            GVariantBuilder result;
            g_variant_builder_init(&result, G_VARIANT_TYPE("a(ia{sv})"));
            gint32 id = 0;
            bool any = false;
            while (g_variant_iter_next(&iter, "i", &id)) {
                any = true;
                GVariant* props = nullptr;
                if (id == 0) {
                    props = self->root_props();
                } else if (id >= 1 && static_cast<size_t>(id) <= self->rows.size()) {
                    props = self->item_props(self->rows[static_cast<size_t>(id - 1)]);
                }
                if (props != nullptr) {
                    g_variant_builder_add(&result, "(i@a{sv})", id, props);
                }
            }
            if (!any) {
                g_variant_builder_add(&result, "(i@a{sv})", 0, self->root_props());
                for (size_t i = 0; i < self->rows.size(); ++i) {
                    g_variant_builder_add(&result, "(i@a{sv})", static_cast<gint32>(i + 1),
                                          self->item_props(self->rows[i]));
                }
            }
            g_variant_unref(ids_variant);
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(@a(ia{sv}))",
                                          g_variant_ref_sink(g_variant_builder_end(&result))));
        } else if (method == "GetProperty") {
            gint32 id = 0;
            const gchar* name = nullptr;
            g_variant_get(parameters, "(i&s)", &id, &name);
            GVariant* props = nullptr;
            if (id == 0) {
                props = self->root_props();
            } else if (id >= 1 && static_cast<size_t>(id) <= self->rows.size()) {
                props = self->item_props(self->rows[static_cast<size_t>(id - 1)]);
            }
            GVariant* found = props != nullptr ? g_variant_lookup_value(props, name, nullptr) : nullptr;
            if (props != nullptr) g_variant_unref(props);
            if (found == nullptr) {
                g_dbus_method_invocation_return_dbus_error(
                    invocation, "org.freedesktop.DBus.Error.InvalidArgs", "Bilinmeyen özellik");
                return;
            }
            GVariant* ret = g_variant_ref_sink(g_variant_new("(v)", found));
            g_variant_unref(found);
            g_dbus_method_invocation_return_value(invocation, ret);
        } else if (method == "Event") {
            gint32 id = 0;
            const gchar* event_name = nullptr;
            guint32 timestamp = 0;
            GVariant* data_variant = g_variant_get_child_value(parameters, 2);
            g_variant_get_child(parameters, 0, "i", &id);
            g_variant_get_child(parameters, 1, "&s", &event_name);
            g_variant_get_child(parameters, 3, "u", &timestamp);
            (void)timestamp;
            std::string event = event_name != nullptr ? event_name : "";
            g_variant_unref(data_variant);
            g_dbus_method_invocation_return_value(invocation, nullptr);
            if (event == "clicked" && id >= 1 && static_cast<size_t>(id) <= self->rows.size()) {
                const MenuRow& row = self->rows[static_cast<size_t>(id - 1)];
                if (!row.separator) self->dispatch_action(row.action);
            }
        } else if (method == "EventGroup") {
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(@ai)", empty_int_array()));
        } else if (method == "AboutToShow") {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", FALSE));
        } else if (method == "AboutToShowGroup") {
            g_dbus_method_invocation_return_value(
                invocation,
                g_variant_new("(@ai@ai)", empty_int_array(), empty_int_array()));
        } else {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.DBus.Error.UnknownMethod", method_name);
        }
    }

    static GVariant* on_menu_get_property(GDBusConnection*, const gchar*, const gchar*,
                                          const gchar*, const gchar* property_name, GError**,
                                          gpointer data) {
        auto* self = static_cast<Impl*>(data);
        return self->menu_property(property_name);
    }

    // ---------------------------------------------------------------- yaşam döngüsü
    bool start() {
        if (started) return true;
        GError* error = nullptr;
        bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
        if (bus == nullptr) {
            log_error(std::string("Oturum veri yoluna bağlanılamadı: ") +
                      (error != nullptr ? error->message : "bilinmeyen hata"));
            if (error != nullptr) g_error_free(error);
            return false;
        }
        bus_name = "org.kde.StatusNotifierItem.pc_power_monitor.p" + std::to_string(getpid());
        icon_pixmaps = make_icon_pixmaps();
        label.clear();
        tooltip_title = "PC Güç İzleme";
        tooltip_desc = "Veri bekleniyor…";
        rows = build_menu_rows(nullptr);
        revision = 1;

        sni_node = g_dbus_node_info_new_for_xml(kSniXml, &error);
        if (sni_node == nullptr) {
            log_error(std::string("SNI XML hatası: ") + (error ? error->message : ""));
            if (error != nullptr) g_error_free(error);
            stop();
            return false;
        }
        GDBusInterfaceInfo* sni_iface = g_dbus_node_info_lookup_interface(sni_node, kSniInterface);
        sni_vtable.method_call = on_sni_method_call;
        sni_vtable.get_property = on_sni_get_property;
        sni_vtable.set_property = nullptr;
        sni_registration = g_dbus_connection_register_object(
            bus, kSniPath, sni_iface, &sni_vtable, this, nullptr, &error);
        if (sni_registration == 0) {
            log_error(std::string("SNI nesnesi kaydedilemedi: ") +
                      (error ? error->message : ""));
            if (error != nullptr) g_error_free(error);
            stop();
            return false;
        }

        menu_node = g_dbus_node_info_new_for_xml(kMenuXml, &error);
        if (menu_node == nullptr) {
            log_error(std::string("DBusMenu XML hatası: ") + (error ? error->message : ""));
            if (error != nullptr) g_error_free(error);
            stop();
            return false;
        }
        GDBusInterfaceInfo* menu_iface = g_dbus_node_info_lookup_interface(menu_node, kMenuInterface);
        menu_vtable.method_call = on_menu_method_call;
        menu_vtable.get_property = on_menu_get_property;
        menu_vtable.set_property = nullptr;
        menu_registration = g_dbus_connection_register_object(
            bus, kMenuPath, menu_iface, &menu_vtable, this, nullptr, &error);
        if (menu_registration == 0) {
            log_error(std::string("DBusMenu nesnesi kaydedilemedi: ") +
                      (error ? error->message : ""));
            if (error != nullptr) g_error_free(error);
            stop();
            return false;
        }

        started = true;
        name_id = g_bus_own_name_on_connection(bus, bus_name.c_str(), G_BUS_NAME_OWNER_FLAGS_NONE,
                                               on_name_acquired, on_name_lost, this, nullptr);
        watcher_id = g_bus_watch_name_on_connection(
            bus, "org.kde.StatusNotifierWatcher", G_BUS_NAME_WATCHER_FLAGS_NONE,
            on_watcher_appeared, on_watcher_vanished, this, nullptr);
        return true;
    }

    void stop() {
        if (!started) return;
        started = false;
        if (watcher_id != 0) {
            g_bus_unwatch_name(watcher_id);
            watcher_id = 0;
        }
        if (name_id != 0) {
            g_bus_unown_name(name_id);
            name_id = 0;
        }
        if (sni_registration != 0 && bus != nullptr) {
            g_dbus_connection_unregister_object(bus, sni_registration);
            sni_registration = 0;
        }
        if (menu_registration != 0 && bus != nullptr) {
            g_dbus_connection_unregister_object(bus, menu_registration);
            menu_registration = 0;
        }
        name_acquired = false;
        watcher_owner.clear();
        registered_owner.clear();
    }

    // ---------------------------------------------------------------- güncelleme
    void update(const State* state) {
        if (!started || bus == nullptr) return;
        const bool show_watts = state != nullptr ? state->system.panel_show_watts : true;
        const std::string new_label = build_topbar_label(state, show_watts);
        const auto [title, description] = build_tooltip(state);

        GVariantBuilder changed;
        g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
        bool has_changes = false;
        if (new_label != label) {
            label = new_label;
            prop_string(&changed, "XAyatanaLabel", label);
            has_changes = true;
        }
        if (title != tooltip_title || description != tooltip_desc) {
            tooltip_title = title;
            tooltip_desc = description;
            g_variant_builder_add(&changed, "{sv}", "ToolTip", self_tooltip_variant());
            has_changes = true;
        }
        if (has_changes) emit_properties_changed(&changed);

        std::vector<MenuRow> new_rows = build_menu_rows(state);
        bool same_structure = new_rows.size() == rows.size();
        if (same_structure) {
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].separator != new_rows[i].separator || rows[i].key != new_rows[i].key) {
                    same_structure = false;
                    break;
                }
            }
        }
        if (!same_structure) {
            rows = std::move(new_rows);
            ++revision;
            emit_layout_updated();
            return;
        }
        std::vector<std::pair<int, std::string>> updates;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].label != new_rows[i].label && !new_rows[i].separator) {
                updates.emplace_back(static_cast<int>(i + 1), new_rows[i].label);
            }
        }
        rows = std::move(new_rows);
        emit_items_updated(updates);
    }

    GVariant* self_tooltip_variant() const {
        return g_variant_new("(s@a(iiay)ss)", "", empty_pixmaps(), tooltip_title.c_str(),
                             tooltip_desc.c_str());
    }
};

Indicator::Indicator(std::function<void(bool)> on_open, std::function<void()> on_quit)
    : impl_(std::make_unique<Impl>(std::move(on_open), std::move(on_quit))) {}

Indicator::~Indicator() = default;

bool Indicator::start() { return impl_->start(); }
void Indicator::stop() { impl_->stop(); }
void Indicator::update(const State* state) { impl_->update(state); }

}  // namespace pcpower
