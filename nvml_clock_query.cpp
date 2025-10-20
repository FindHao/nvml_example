#include <nvml.h>
#include <iostream>
#include <vector>
#include <thread>
#include <chrono>
#include <iomanip>
#include <cstdlib>

static void check(nvmlReturn_t r, const char* where){
    if(r!=NVML_SUCCESS){
        std::cerr << "[NVML] " << where << " failed: " << nvmlErrorString(r) << "\n";
        std::exit(1);
    }
}

struct Chan {
    const char* label;
    nvmlSamplingType_t type;
    unsigned long long lastTs = 0ULL;
    unsigned long long lastPrintedTs = 0ULL;
    bool supported = true;
};

static bool fetch_and_print(nvmlDevice_t dev, Chan& ch){
    if(!ch.supported) return false;

    unsigned int n = 0;
    nvmlValueType_t valType;
    nvmlReturn_t r = nvmlDeviceGetSamples(dev, ch.type, ch.lastTs, &valType, &n, nullptr);

    if(r == NVML_ERROR_NOT_SUPPORTED){
        ch.supported = false;
        std::cerr << "[INFO] " << ch.label << " sampling not supported on this GPU.\n";
        return false;
    }
    if(r == NVML_ERROR_NOT_FOUND || n == 0)
        return false; // no new data yet

    check(r, "nvmlDeviceGetSamples(count)");

    std::vector<nvmlSample_t> buf(n);
    r = nvmlDeviceGetSamples(dev, ch.type, ch.lastTs, &valType, &n, buf.data());
    if(r == NVML_ERROR_NOT_FOUND || n == 0) return false;
    check(r, "nvmlDeviceGetSamples(data)");

    for(unsigned i=0; i<n; ++i){
        const auto& s = buf[i];
        unsigned long long mhz = 0ULL;
        switch(valType){
            case NVML_VALUE_TYPE_UNSIGNED_INT:       mhz = s.sampleValue.uiVal;  break;
            case NVML_VALUE_TYPE_UNSIGNED_LONG:      mhz = s.sampleValue.ulVal;  break;
            case NVML_VALUE_TYPE_UNSIGNED_LONG_LONG: mhz = s.sampleValue.ullVal; break;
            default: break;
        }

        double dt_ms = 0.0;
        if(ch.lastPrintedTs && s.timeStamp >= ch.lastPrintedTs)
            dt_ms = (s.timeStamp - ch.lastPrintedTs) / 1000.0;

        std::cout << ch.label << "\t" << s.timeStamp << "\t"
                  << std::fixed << std::setprecision(2) << dt_ms << "\t"
                  << mhz << "\n";

        ch.lastPrintedTs = s.timeStamp;
        ch.lastTs = s.timeStamp;
    }

    ch.lastTs = buf.back().timeStamp;
    return true;
}

int main(int argc, char** argv){
    unsigned gpuIndex = 0;
    int sleep_ms = 50;
    if(argc >= 2) gpuIndex = std::strtoul(argv[1], nullptr, 10);
    if(argc >= 3) sleep_ms = std::atoi(argv[2]);

    check(nvmlInit(), "nvmlInit");

    unsigned int devCount = 0;
    check(nvmlDeviceGetCount(&devCount), "nvmlDeviceGetCount");
    if(gpuIndex >= devCount){
        std::cerr << "GPU index " << gpuIndex << " out of range (0.." << (devCount?devCount-1:0) << ")\n";
        return 1;
    }

    nvmlDevice_t dev;
    check(nvmlDeviceGetHandleByIndex(gpuIndex, &dev), "nvmlDeviceGetHandleByIndex");

    Chan sm  { "SM_CLOCK_MHz",  NVML_PROCESSOR_CLK_SAMPLES };
    Chan mem { "MEM_CLOCK_MHz", NVML_MEMORY_CLK_SAMPLES    };

    std::cout << "GPU " << gpuIndex << " live SM/MEM clock samples (timestamp_us, Δt_ms, MHz).\n";
    std::cout << "Label\tTimestamp(us)\tΔt(ms)\tValue\n";
    std::cout.flush();

    while(true){
        fetch_and_print(dev, sm);
        fetch_and_print(dev, mem);
        std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
    }

    nvmlShutdown();
    return 0;
}
