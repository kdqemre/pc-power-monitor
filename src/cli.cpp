#include "cli.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <glib.h>

#include "common.hpp"
#include "config.hpp"
#include "dashboard.hpp"
#include "daemon.hpp"
#include "metrics.hpp"

namespace pcpower {

namespace {

constexpr const char* kServiceName = "pc-power-monitor.service";

void print_usage() {
    std::printf(
        "Kullanım: pc-power <komut> [seçenek]\n\n"
        "PC güç tüketimi izleyici: anlık tüketim, günlük/haftalık/aylık toplamlar.\n\n"
        "Komutlar:\n"
        "  daemon              Arka plan toplayıcı + tray simgesi (systemd servisi)\n"
        "  dashboard [--settings]  İstatistik panelini aç\n"
        "  status              Anlık özeti terminale yazdır\n"
        "  start|stop|restart  Arka plan servisini yönet\n"
        "  version             Sürümü yazdır\n");
}

int command_status() {
    const auto text = read_text_file(state_path());
    if (!text) {
        std::printf("PC Güç İzleme verisi bulunamadı. Başlatmak için: pc-power start\n");
        return 1;
    }
    const auto parsed = state_from_json(*text);
    if (!parsed) {
        std::printf("PC Güç İzleme verisi okunamadı. Başlatmak için: pc-power start\n");
        return 1;
    }
    const State& state = *parsed;
    const double age = wall_time() - state.generated_at;
    if (age <= 3.0) {
        std::printf("PC Güç İzleme — CANLI\n");
    } else if (age <= 15.0) {
        std::printf("PC Güç İzleme — veri %.0f sn gecikmeli\n", age);
    } else {
        std::printf("PC Güç İzleme — servis kapalı olabilir (son veri %.0f sn önce)\n", age);
    }
    const Live& live = state.live;
    std::printf("Anlık: %s (ölçülen %s, tahmin %s)\n",
                format_watts(live.total_w).c_str(),
                format_watts(live.measured_w).c_str(),
                format_watts(live.estimated_w).c_str());
    for (const auto& component : live.components) {
        std::printf("  %s: %s (%s) — %s\n", component.name.c_str(),
                    format_watts(component.w).c_str(), source_label(component.source).c_str(),
                    component.detail.c_str());
    }
    std::vector<std::string> temps;
    if (live.cpu_temp_c.has_value()) {
        temps.push_back("CPU " + format_number(*live.cpu_temp_c, 0) + "°C");
    }
    if (live.gpu_temp_c.has_value()) {
        temps.push_back("GPU " + format_number(*live.gpu_temp_c, 0) + "°C");
    }
    if (!temps.empty()) {
        std::string line = "Sıcaklık: ";
        for (size_t i = 0; i < temps.size(); ++i) {
            if (i > 0) line += " · ";
            line += temps[i];
        }
        std::printf("%s\n", line.c_str());
    }
    const struct {
        const char* prefix;
        const PeriodTotal* total;
    } periods[] = {
        {"Bugün", &state.totals.today},
        {"Bu hafta", &state.totals.week},
        {"Bu ay", &state.totals.month},
    };
    for (const auto& item : periods) {
        const PeriodTotal& total = *item.total;
        const double tariff = total.tariff > 0.0 ? total.tariff : state.system.tariff;
        std::string line = std::string(item.prefix) + ": " + format_kwh(total.kwh);
        const auto cost = format_cost(total.kwh, tariff);
        if (cost.has_value()) line += " · " + *cost;
        line += " · ort. " + format_watts(total.avg_w, 0) + " · zirve " +
                format_watts(total.peak_w, 0);
        std::printf("%s\n", line.c_str());
    }
    return age <= 15.0 ? 0 : 1;
}

int command_systemctl(const std::string& action) {
    std::vector<std::string> args = {"systemctl", "--user", action, kServiceName};
    std::vector<gchar*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    GError* error = nullptr;
    gint wait_status = 0;
    const gboolean ok = g_spawn_sync(nullptr, argv.data(), nullptr,
                                     G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, nullptr,
                                     &wait_status, &error);
    if (!ok) {
        std::fprintf(stderr, "systemctl çalıştırılamadı: %s\n",
                     error != nullptr ? error->message : "bilinmeyen hata");
        if (error != nullptr) g_error_free(error);
        return 1;
    }
    if (!g_spawn_check_wait_status(wait_status, nullptr)) {
        std::fprintf(stderr, "Servis yönetilemedi. Kurulum için: scripts/install.sh\n");
        return 1;
    }
    return 0;
}

}  // namespace

int cli_main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 0;
    }
    const std::string command = argv[1];
    if (command == "version" || command == "--version" || command == "-V") {
        std::printf("pc-power %s (C++)\n", kVersion);
        return 0;
    }
    if (command == "help" || command == "--help" || command == "-h") {
        print_usage();
        return 0;
    }
    if (command == "status") return command_status();
    if (command == "daemon") return run_daemon();
    if (command == "start" || command == "stop" || command == "restart") {
        return command_systemctl(command);
    }
    if (command == "dashboard") {
        bool settings = false;
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--settings") {
                settings = true;
            } else if (arg == "--help" || arg == "-h") {
                print_usage();
                return 0;
            } else {
                std::fprintf(stderr, "Bilinmeyen dashboard seçeneği: %s\n", arg.c_str());
                return 2;
            }
        }
        return run_dashboard(settings);
    }
    std::fprintf(stderr, "Bilinmeyen komut: %s\n\n", command.c_str());
    print_usage();
    return 2;
}

}  // namespace pcpower
