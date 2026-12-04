#include "adapters/vision/tensorrt-loader.hpp"

#include <dlfcn.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

namespace sst::vision {

auto LoadTensorRtDetector(const std::string& engine_path) -> std::shared_ptr<IDetector> {
    const auto library_path = std::filesystem::read_symlink("/proc/self/exe").parent_path() /
                              "libsst_tensorrt_detector.so";
    void* library = dlopen(library_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        throw std::runtime_error(std::string("TensorRT adapter unavailable: ") + dlerror());
    }
    auto* create = reinterpret_cast<IDetector* (*)(const char*)>(
        dlsym(library, "CreateTensorRtDetector"));
    if (create == nullptr) {
        dlclose(library);
        throw std::runtime_error("TensorRT adapter factory unavailable");
    }
    try {
        return {create(engine_path.c_str()), [library](IDetector* detector) {
                    delete detector;
                    dlclose(library);
                }};
    } catch (...) {
        dlclose(library);
        throw;
    }
}

}  // namespace sst::vision
