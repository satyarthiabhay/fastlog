from conan import ConanFile
from conan.tools.cmake import CMake, cmake_layout


class FastlogConan(ConanFile):
    name = "fastlog"
    version = "1.0.0"
    package_type = "header-library"
    settings = "os", "compiler", "build_type", "arch"
    exports_sources = "CMakeLists.txt", "cmake/*", "include/*", "LICENSE"

    def layout(self):
        cmake_layout(self)

    def package_id(self):
        self.info.clear()

    def build(self):
        cmake = CMake(self)
        cmake.configure(variables={"FASTLOG_BUILD_TESTS": "OFF",
                                   "FASTLOG_BUILD_BENCH": "OFF",
                                   "FASTLOG_BUILD_EXAMPLES": "OFF"})
        cmake.build()

    def package(self):
        cmake = CMake(self)
        cmake.install()

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "fastlog")
        self.cpp_info.set_property("cmake_target_name", "fastlog::fastlog")
