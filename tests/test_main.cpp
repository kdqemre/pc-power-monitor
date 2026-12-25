#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>

#include "harness.hpp"

int main() {
    setenv("TZ", "Europe/Istanbul", 1);
    tzset();
    int passed = 0;
    for (const auto& test : pctest::registry()) {
        pctest::current_test() = test.name;
        const int before = pctest::failures();
        try {
            test.fn();
        } catch (const std::exception& exc) {
            pctest::report_failure(__FILE__, __LINE__,
                                   std::string("beklenmeyen istisna: ") + exc.what());
        } catch (...) {
            pctest::report_failure(__FILE__, __LINE__, "beklenmeyen istisna");
        }
        if (pctest::failures() == before) {
            ++passed;
            std::printf("ok   %s\n", test.name.c_str());
        } else {
            std::printf("FAIL %s\n", test.name.c_str());
        }
    }
    std::printf("\n%d/%zu test geçti, %d kontrol, %d hata\n", passed, pctest::registry().size(),
                pctest::checks(), pctest::failures());
    return pctest::failures() == 0 ? 0 : 1;
}
