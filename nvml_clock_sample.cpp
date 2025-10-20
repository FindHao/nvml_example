// nvml_clock_samples_safe.cpp
#include <nvml.h>
#include <iostream>
#include <vector>
#include <thread>
#include <chrono>
#include <cstdlib>
#include <cstring>

static void check(nvmlReturn_t r, const char* where) {
    if (r != NVML_SUCCESS) {
        std::cerr << "[NVML] " << where << " failed: " << nvmlErrorString(r) << "\n";
        std::exit(1);
    }
}

struct Chan {
    const char* label;
    nvmlSamplingType_t type;
    unsigned long long lastTs = 0ULL;
    size_t printed = 0;
    bool tried = false;
    bool supported = true;
};

static bool pull_once(nvmlDevice_t dev, Chan& ch, size_t limit, bool verbose) {
    unsigned int count = 0;
    nvmlValueType_t valType;
    nvmlReturn_t r = nvmlDeviceGetSamples(dev, ch.type, ch.lastTs, &valType, &count, nullptr);
    ch.tried = true;

    if (r == NVML_ERROR_NOT_SUPPORTED) {
        ch.supported = false;
        if (verbose) std::cerr << "[INFO] " << ch.label << " samples NOT supported on this GPU/mode.\n";
        return false;
    }
    if (r == NVML_ERROR_NOT_FOUND || count == 0) {
        if (verbose) std::cerr << "[INFO] " << ch.label << ": no new samples yet (buffer empty).\n";
        return false;
    }
    if (r != NVML_SUCCESS) {
        std::cerr << "[NVML] getSamples(count) failed: " << nvmlErrorString(r) << "\n";
        std::exit(1);
    }

    std::vector<nvmlSample_t> buf(count);
    r = nvmlDeviceGetSamples(dev, ch.type, ch.lastTs, &valType, &count, buf.data());
    if (r == NVML_ERROR_NOT_FOUND || count == 0) {
        if (verbose) std::cerr << "[INFO] " << ch.label << ": no samples on second fetch.\n";
        return false;
    }
    if (r == NVML_ERROR_NOT_SUPPORTED) {
        ch.supported = false;
        if (verbose) std::cerr << "[INFO] " << ch.label << " samples NOT supported on second fetch.\n";
        return false;
    }
    if (r != NVML_SUCCESS) {
        std::cerr << "[NVML] getSamples(data) failed: " << nvmlErrorString(r) << "\n";
        std::exit(1);
    }

    for (unsigned i = 0; i < count && ch.printed < limit; ++i) {
        const auto& s = buf[i];
        unsigned long long val = 0ULL;
        switch (valType) {
            case NVML_VALUE_TYPE_UNSIGNED_INT:        val = s.sampleValue.uiVal;  break;
            case NVML_VALUE_TYPE_UNSIGNED_LONG:       val = s.sampleValue.ulVal;  break;
            case NVML_VALUE_TYPE_UNSIGNED_LONG_LONG:  val = s.sampleValue.ullVal; break;
            default: break;
        }
        std::cout << ch.label << "\t" << s.timeStamp << "\t" << val << "\n";
        ch.lastTs = s.timeStamp;
        ch.printed++;
    }
    // advance watermark
    ch.lastTs = buf.back().timeStamp;
    return (count > 0);
}

int main(int argc, char** argv) {
    unsigned gpuIndex = 0;
    size_t limit = 100;            // lines per type
    double timeout_s = 5.0;        // overall timeout
    if (argc >= 2) gpuIndex  = (unsigned)std::strtoul(argv[1], nullptr, 10);
    if (argc >= 3) limit     = (size_t)std::strtoul(argv[2], nullptr, 10);
    if (argc >= 4) timeout_s = std::strtod(argv[3], nullptr);

    check(nvmlInit(), "nvmlInit");

    unsigned int devCount = 0;
    check(nvmlDeviceGetCount(&devCount), "nvmlDeviceGetCount");
    if (gpuIndex >= devCount) {
        std::cerr << "GPU index " << gpuIndex << " out of range (0.." << (devCount?devCount-1:0) << ")\n";
        return 1;
    }
    nvmlDevice_t dev;
    check(nvmlDeviceGetHandleByIndex(gpuIndex, &dev), "nvmlDeviceGetHandleByIndex");

    // Prefer POWER first (most reliable), then SM/MEM clocks
    Chan power{ "POWER_mW",      NVML_TOTAL_POWER_SAMPLES };
    Chan sm   { "SM_CLOCK_MHz",  NVML_PROCESSOR_CLK_SAMPLES };
    Chan mem  { "MEM_CLOCK_MHz", NVML_MEMORY_CLK_SAMPLES };

    std::cout << "GPU " << gpuIndex
              << " clock/power samples (timestamp_us, value). Limit per type = "
              << limit << ", timeout = " << timeout_s << "s\n"
              << "Label\tTimestamp(us)\tValue\n";

    auto t0 = std::chrono::steady_clock::now();
    bool got_any = false;

    while (true) {
        bool any_progress = false;

        if (power.printed < limit && power.supported)
            any_progress |= pull_once(dev, power, limit, /*verbose*/true);

        // if still nothing, try clocks
        if (!any_progress) {
            if (sm.printed < limit && sm.supported)
                any_progress |= pull_once(dev, sm, limit, /*verbose*/true);
            if (mem.printed < limit && mem.supported)
                any_progress |= pull_once(dev, mem, limit, /*verbose*/true);
        }

        got_any |= any_progress;

        // done if printed at least one type fully
        if (power.printed >= limit || (sm.printed >= limit && mem.printed >= limit))
            break;

        // timeout?
        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - t0).count();
        if (elapsed > timeout_s && !got_any) {
            std::cerr << "[WARN] No samples observed in " << timeout_s
                      << "s. Possible causes: GPU idle, sample type unsupported (MIG), or clkmon disabled.\n"
                      << "Tips: start a GPU workload; try POWER first; or run without MIG for full fields.\n";
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }

    nvmlShutdown();
    return 0;
}
