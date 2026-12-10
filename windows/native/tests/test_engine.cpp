#include <iostream>

namespace ruswitcher { bool run_engine_state_tests(); }

int main() {
    if (!ruswitcher::run_engine_state_tests()) return 1;
    std::cout << "[PASS] Engine state regressions (no hooks or injected input)\n";
}
