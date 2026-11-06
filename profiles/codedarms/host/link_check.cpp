// Link check for the Coded Arms AOT corpus: registers every generated unit and
// import wrapper with a runtime, then exits. Linking proves every symbol the
// generated code references exists; running it proves registration works.
// It does not load BOOT.BIN or execute guest code.
#include "psprecomp/runtime.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        psprecomp::Runtime runtime;
        psprecomp::register_generated_functions(runtime);
        std::cout << "Coded Arms generated code registered\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "registration failed: " << error.what() << '\n';
        return 1;
    }
}
