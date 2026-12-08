#include "adapters/vision/tensorrt-detector.hpp"

#include <NvInfer.h>
#include <cuda.h>
#include <cuda_runtime.h>
#include <nvrtc.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "adapters/vision/detector-input-shape.hpp"

namespace sst::vision {
namespace {
constexpr int kBatch = 2;
constexpr int kBoxes = 300;
constexpr int kClasses = 91;
constexpr int kBlockSize = 16;
constexpr std::size_t kDetsCount = static_cast<std::size_t>(kBatch) * kBoxes * 4;
constexpr std::size_t kLabelsCount = static_cast<std::size_t>(kBatch) * kBoxes * kClasses;

// Kept identical to the e2e-spike NV12 nearest-neighbor RGB/Imagenet preparation.
constexpr const char* kPrepareKernel = R"CUDA(
extern "C" __global__ void prepare(const unsigned char* y, const unsigned char* uv,
 int py, int puv, int sw, int sh, float* tensor, int w, int h, int batch) {
 int x = blockIdx.x * blockDim.x + threadIdx.x, row = blockIdx.y * blockDim.y + threadIdx.y;
 if (x >= w || row >= h) return;
 int sx = min(sw - 1, (int)((x + .5f) * sw / w));
 int sy = min(sh - 1, (int)((row + .5f) * sh / h));
 float Y = y[sy * py + sx], U = uv[(sy / 2) * puv + (sx & ~1)] - 128.f;
 float V = uv[(sy / 2) * puv + (sx & ~1) + 1] - 128.f;
 int offset = batch * 3 * w * h + row * w + x;
 tensor[offset] = (fminf(255.f, fmaxf(0.f, Y + 1.402f * V)) / 255.f - .485f) / .229f;
 tensor[offset + w * h] = (fminf(255.f, fmaxf(0.f, Y - .344136f * U - .714136f * V)) / 255.f - .456f) / .224f;
 tensor[offset + 2 * w * h] = (fminf(255.f, fmaxf(0.f, Y + 1.772f * U)) / 255.f - .406f) / .225f;
}
)CUDA";

struct Logger final : nvinfer1::ILogger {
    void log(Severity severity, const char* message) noexcept override {
        if (severity <= Severity::kERROR) {
            std::fprintf(stderr, "TensorRT: %s\n", message);
        }
    }
};

template <typename T>
struct TrtDeleter {
    void operator()(T* ptr) const { delete ptr; }
};

void Check(cudaError_t result, const char* action) {
    if (result != cudaSuccess) {
        throw std::runtime_error(std::string(action) + ": " + cudaGetErrorString(result));
    }
}

void Check(CUresult result, const char* action) {
    if (result != CUDA_SUCCESS) {
        const char* detail = nullptr;
        cuGetErrorString(result, &detail);
        throw std::runtime_error(std::string(action) + ": " +
                                 (detail != nullptr ? detail : "CUDA error"));
    }
}

void Check(nvrtcResult result, const char* action) {
    if (result != NVRTC_SUCCESS) {
        throw std::runtime_error(std::string(action) + ": " + nvrtcGetErrorString(result));
    }
}

void Require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

auto HasShape(nvinfer1::Dims shape, std::initializer_list<std::int64_t> expected) -> bool {
    if (shape.nbDims != static_cast<int>(expected.size())) {
        return false;
    }
    return std::equal(expected.begin(), expected.end(), shape.d);
}

}  // namespace

struct TensorRtDetector::Impl {
    Logger logger;
    std::unique_ptr<nvinfer1::IRuntime, TrtDeleter<nvinfer1::IRuntime>> runtime;
    std::unique_ptr<nvinfer1::ICudaEngine, TrtDeleter<nvinfer1::ICudaEngine>> engine;
    std::unique_ptr<nvinfer1::IExecutionContext, TrtDeleter<nvinfer1::IExecutionContext>> context;
    CUmodule module{nullptr};
    CUfunction prepare{nullptr};
    cudaStream_t stream{nullptr};
    int input_side{0};
    void* input{nullptr};
    void* dets{nullptr};
    void* labels{nullptr};
    std::array<float, kDetsCount> host_dets{};
    std::array<float, kLabelsCount> host_labels{};

    explicit Impl(const std::string& engine_path) {
        try {
            Initialize(engine_path);
        } catch (...) {
            Cleanup();
            throw;
        }
    }

    void Initialize(const std::string& engine_path) {
        std::ifstream file(engine_path, std::ios::binary);
        Require(file.good(), "TensorRT engine file unavailable: " + engine_path);
        const std::vector<char> bytes(std::istreambuf_iterator<char>{file}, {});
        Require(!file.bad() && !bytes.empty(), "TensorRT engine file empty or unreadable");
        runtime.reset(nvinfer1::createInferRuntime(logger));
        Require(runtime != nullptr, "TensorRT runtime unavailable");
        engine.reset(runtime->deserializeCudaEngine(bytes.data(), bytes.size()));
        Require(engine != nullptr, "TensorRT engine incompatible or invalid");
        context.reset(engine->createExecutionContext());
        Require(context != nullptr, "TensorRT execution context unavailable");
        ValidateTensors();
        Check(cudaFree(nullptr), "initialize CUDA runtime");
        Check(cuInit(0), "initialize CUDA driver");
        nvrtcProgram program = nullptr;
        Check(nvrtcCreateProgram(&program, kPrepareKernel, "prepare.cu", 0, nullptr, nullptr),
              "create NVRTC program");
        std::string ptx;
        try {
            const std::array flags = {"--gpu-architecture=compute_87", "--std=c++14"};
            const auto result =
                nvrtcCompileProgram(program, static_cast<int>(flags.size()), flags.data());
            if (result != NVRTC_SUCCESS) {
                std::size_t log_size = 0;
                Check(nvrtcGetProgramLogSize(program, &log_size), "NVRTC log size");
                std::string log(log_size, '\0');
                Check(nvrtcGetProgramLog(program, log.data()), "NVRTC log");
                throw std::runtime_error("NVRTC compile: " + log);
            }
            std::size_t size = 0;
            Check(nvrtcGetPTXSize(program, &size), "NVRTC PTX size");
            ptx.resize(size);
            Check(nvrtcGetPTX(program, ptx.data()), "NVRTC PTX");
        } catch (...) {
            nvrtcDestroyProgram(&program);
            throw;
        }
        Check(nvrtcDestroyProgram(&program), "destroy NVRTC program");
        Check(cuModuleLoadData(&module, ptx.data()), "load CUDA prepare kernel");
        Check(cuModuleGetFunction(&prepare, module, "prepare"), "find CUDA prepare kernel");
        Check(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking), "create detector stream");
        Check(cudaMalloc(&input, static_cast<std::size_t>(kBatch) * 3 * input_side * input_side *
                                     sizeof(float)),
              "allocate input");
        Check(cudaMalloc(&dets, kDetsCount * sizeof(float)), "allocate dets");
        Check(cudaMalloc(&labels, kLabelsCount * sizeof(float)), "allocate labels");
        for (int i = 0; i < engine->getNbIOTensors(); ++i) {
            const char* name = engine->getIOTensorName(i);
            void* address = nullptr;
            if (engine->getTensorIOMode(name) == nvinfer1::TensorIOMode::kINPUT) {
                address = input;
            } else {
                address = std::string(name) == "dets" ? dets : labels;
            }
            Require(context->setTensorAddress(name, address),
                    std::string("cannot bind TensorRT tensor: ") + name);
        }
    }

    void ValidateTensors() {
        Require(engine->getNbIOTensors() == 3,
                "TensorRT engine requires one input and two outputs");
        int inputs = 0;
        bool has_dets = false;
        bool has_labels = false;
        for (int i = 0; i < engine->getNbIOTensors(); ++i) {
            const char* name = engine->getIOTensorName(i);
            Require(engine->getTensorDataType(name) == nvinfer1::DataType::kFLOAT,
                    std::string("TensorRT requires FP32 I/O: ") + name);
            if (engine->getTensorIOMode(name) == nvinfer1::TensorIOMode::kINPUT) {
                ++inputs;
                const auto shape = engine->getTensorShape(name);
                Require(shape.nbDims == 4,
                        "TensorRT input must be static [2,3,512,512] or [2,3,640,640]");
                input_side = DetectorInputSide({shape.d[0], shape.d[1], shape.d[2], shape.d[3]});
                Require(context->setInputShape(name, shape), "TensorRT input shape rejected");
            } else {
                const std::string output(name);
                Require(output == "dets" || output == "labels",
                        "TensorRT output must be dets or labels");
                (output == "dets" ? has_dets : has_labels) = true;
            }
        }
        Require(inputs == 1 && has_dets && has_labels,
                "TensorRT engine requires one input and dets/labels outputs");
        for (int i = 0; i < engine->getNbIOTensors(); ++i) {
            const char* name = engine->getIOTensorName(i);
            const bool is_input = engine->getTensorIOMode(name) == nvinfer1::TensorIOMode::kINPUT;
            const auto shape = context->getTensorShape(name);
            bool valid_shape = false;
            if (is_input) {
                valid_shape = HasShape(shape, {kBatch, 3, input_side, input_side});
            } else if (std::string(name) == "dets") {
                valid_shape = HasShape(shape, {kBatch, kBoxes, 4});
            } else {
                valid_shape = HasShape(shape, {kBatch, kBoxes, kClasses});
            }
            Require(valid_shape, std::string("TensorRT tensor shape mismatch: ") + name);
        }
    }

    ~Impl() { Cleanup(); }

    void Cleanup() {
        if (stream != nullptr && cudaStreamSynchronize(stream) != cudaSuccess) {
            std::terminate();
        }
        context.reset();
        if (labels != nullptr) {
            cudaFree(labels);
        }
        if (dets != nullptr) {
            cudaFree(dets);
        }
        if (input != nullptr) {
            cudaFree(input);
        }
        if (stream != nullptr) {
            cudaStreamDestroy(stream);
        }
        if (module != nullptr) {
            cuModuleUnload(module);
        }
    }

    void Prepare(const sst::capture::VideoSurface& surface, int batch) {
        const void* luma = surface.luma;
        const void* chroma = surface.chroma;
        int luma_pitch = surface.luma_pitch;
        int chroma_pitch = surface.chroma_pitch;
        int width = static_cast<int>(surface.geometry.width);
        int height = static_cast<int>(surface.geometry.height);
        int target_width = input_side;
        int target_height = input_side;
        std::array args = {reinterpret_cast<void*>(&luma),     reinterpret_cast<void*>(&chroma),
                           static_cast<void*>(&luma_pitch),    static_cast<void*>(&chroma_pitch),
                           static_cast<void*>(&width),         static_cast<void*>(&height),
                           reinterpret_cast<void*>(&input),    static_cast<void*>(&target_width),
                           static_cast<void*>(&target_height), static_cast<void*>(&batch)};
        Check(cuLaunchKernel(prepare, (input_side + kBlockSize - 1) / kBlockSize,
                             (input_side + kBlockSize - 1) / kBlockSize, 1, kBlockSize, kBlockSize,
                             1, 0, reinterpret_cast<CUstream>(stream), args.data(), nullptr),
              "launch CUDA prepare kernel");
    }
};

TensorRtDetector::TensorRtDetector(const std::string& engine_path)
    : impl_(std::make_unique<Impl>(engine_path)) {}
TensorRtDetector::~TensorRtDetector() = default;

auto TensorRtDetector::Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool {
    const auto valid = [](const sst::capture::VideoSurface& surface) {
        const auto width = surface.geometry.width;
        const auto height = surface.geometry.height;
        return surface.luma != nullptr && surface.chroma != nullptr && width > 0 &&
               (width % 2) == 0 && height > 0 && (height % 2) == 0 &&
               width <= static_cast<unsigned>(std::numeric_limits<int>::max()) &&
               height <= static_cast<unsigned>(std::numeric_limits<int>::max()) &&
               surface.luma_pitch >= static_cast<int>(width) &&
               surface.chroma_pitch >= static_cast<int>(width) &&
               surface.format == sst::common::PixelFormat::NV12;
    };
    if (!valid(pair.cam0) || !valid(pair.cam1) ||
        pair.cam0.geometry.width != pair.cam1.geometry.width ||
        pair.cam0.geometry.height != pair.cam1.geometry.height) {
        throw std::invalid_argument("TensorRT requires matching NV12 CUDA pitched GPU surfaces");
    }
    pair.cam0.WaitForProducer();
    pair.cam1.WaitForProducer();
    const auto start = std::chrono::steady_clock::now();
    try {
        impl_->Prepare(pair.cam0, 0);
        impl_->Prepare(pair.cam1, 1);
        Require(impl_->context->enqueueV3(impl_->stream), "TensorRT enqueue failed");
        Check(cudaMemcpyAsync(impl_->host_dets.data(), impl_->dets, sizeof(impl_->host_dets),
                              cudaMemcpyDeviceToHost, impl_->stream),
              "read TensorRT dets");
        Check(cudaMemcpyAsync(impl_->host_labels.data(), impl_->labels, sizeof(impl_->host_labels),
                              cudaMemcpyDeviceToHost, impl_->stream),
              "read TensorRT labels");
        Check(cudaStreamSynchronize(impl_->stream), "synchronize TensorRT inference");
    } catch (...) {
        // Do not release borrowed surfaces while a failed stream still reads them.
        const auto status = cudaDeviceSynchronize();
        if (status != cudaSuccess) {
            std::terminate();
        }
        throw;
    }
    auto set =
        Decode(pair_id, static_cast<std::uint64_t>(pair.pts.count()),
               static_cast<int>(pair.cam0.geometry.width),
               static_cast<int>(pair.cam0.geometry.height), impl_->host_dets, impl_->host_labels);
    set.inference_latency_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count();
    if (results_) {
        results_(std::move(set));
    }
    return true;
}

}  // namespace sst::vision

extern "C" auto CreateTensorRtDetector(const char* engine_path) -> sst::vision::IDetector* {
    return new sst::vision::TensorRtDetector(engine_path);
}
