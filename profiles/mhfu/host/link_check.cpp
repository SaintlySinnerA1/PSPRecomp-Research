// Link check for the MHFU AOT corpus: registers the main EXE, installs the
// overlay manager, then puts each overlay's header into its region and lets
// the manager swap registrations. Linking proves every generated symbol
// exists; running it proves registration and swapping work. It does not run
// guest code (the overlay bodies are not loaded, only their headers).
#include "mhfu_overlays.hpp"
#include "psprecomp/runtime.hpp"

#include <exception>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    try {
        psprecomp::Runtime runtime;
        psprecomp::register_generated_functions(runtime);
        const std::size_t main_count = runtime.function_count();
        mhfu::install_overlay_manager(runtime);
        std::cout << "main EXE: " << main_count << " registered entries; overlays linked: "
                  << mhfu::overlay_count() << '\n';
        if (argc < 2) return 0;

        // argv[1] = overlays.tsv from extract_overlays.js
        std::ifstream tsv(argv[1]);
        if (!tsv) throw std::runtime_error("cannot open " + std::string(argv[1]));
        std::string line;
        std::getline(tsv, line);
        int swapped = 0, empty = 0;
        while (std::getline(tsv, line)) {
            std::vector<std::string> f;
            std::size_t start = 0;
            for (std::size_t tab; (tab = line.find('\t', start)) != std::string::npos; start = tab + 1)
                f.push_back(line.substr(start, tab - start));
            f.push_back(line.substr(start));
            const auto index = static_cast<std::uint32_t>(std::stoul(f[2]));
            const auto load = static_cast<std::uint32_t>(std::stoul(f[3], nullptr, 16));
            auto &memory = runtime.memory();
            memory.store32(load, 0x336F574Du);
            memory.store32(load + 4u, index);
            memory.store32(load + 8u, load);
            if (!mhfu::sync_overlay_region(runtime, load)) throw std::runtime_error("no swap for " + f[1]);
            // A few overlays are header-only stubs (show_select_task.ovl, 128
            // bytes): nothing to register is right for them.
            if (runtime.function_count() <= main_count) {
                std::cout << "empty overlay: " << f[1] << '\n';
                ++empty;
            }
            ++swapped;
        }
        std::cout << "swapped " << swapped << " overlays (" << empty << " without code); final entry count "
                  << runtime.function_count() << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "link check failed: " << error.what() << '\n';
        return 1;
    }
}
