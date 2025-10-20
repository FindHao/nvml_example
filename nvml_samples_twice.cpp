// nvml_samples_twice.cpp
#include <nvml.h>
#include <iostream>
#include <vector>
#include <thread>
#include <chrono>
#include <iomanip>
#include <cmath>

static void check(nvmlReturn_t r, const char* where) {
    if (r != NVML_SUCCESS) {
        std::cerr << "[NVML] " << where << " failed: " << nvmlErrorString(r) << "\n";
        std::exit(1);
    }
}

struct Stats {
    unsigned long long n = 0;
    long double mean = 0.0L, M2 = 0.0L;
    double minv = 1e300, maxv = -1e300;

    void push(double x_ms) {
        if (x_ms <= 0.0 || !std::isfinite(x_ms)) return;
        n++;
        double delta = x_ms - (double)mean;
        mean += delta / (long double)n;
        M2 += delta * (x_ms - (double)mean);
        if (x_ms < minv) minv = x_ms;
        if (x_ms > maxv) maxv = x_ms;
    }
    double avg() const { return (n? (double)mean : NAN); }
    double stddev() const { return (n>1? std::sqrt((double)(M2/(n-1))) : NAN); }
};

int main() {
    check(nvmlInit(), "nvmlInit");

    nvmlDevice_t dev;
    check(nvmlDeviceGetHandleByIndex(0, &dev), "nvmlDeviceGetHandleByIndex");

    unsigned long long lastTs = 0ULL, lastPrintedTs = 0ULL;
    Stats stats;
    unsigned int totalPrints = 0;

    std::cout << "Sampling GPU 0 (POWER_mW)...\n";

    while (totalPrints < 2) { // ✅ 仅打印两次统计
        unsigned int count = 0;
        nvmlValueType_t valType;
        nvmlReturn_t r = nvmlDeviceGetSamples(dev, NVML_TOTAL_POWER_SAMPLES,
                                              lastTs, &valType, &count, nullptr);
        if (r == NVML_ERROR_NOT_FOUND || count == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        std::vector<nvmlSample_t> buf(count);
        r = nvmlDeviceGetSamples(dev, NVML_TOTAL_POWER_SAMPLES,
                                 lastTs, &valType, &count, buf.data());
        if (r == NVML_ERROR_NOT_FOUND) continue;
        check(r, "nvmlDeviceGetSamples(data)");

        for (unsigned i = 0; i < count; i++) {
            auto& s = buf[i];
            if (lastPrintedTs != 0ULL && s.timeStamp >= lastPrintedTs) {
                double dt_ms = (s.timeStamp - lastPrintedTs) / 1000.0;
                if (dt_ms < 5000.0) stats.push(dt_ms);
            }
            lastPrintedTs = s.timeStamp;
        }
        lastTs = buf.back().timeStamp;

        if (stats.n >= 200) {
            std::cout << std::fixed << std::setprecision(2);
            std::cout << "[Stats " << (++totalPrints) << "] "
                      << "samples=" << stats.n
                      << " avg=" << stats.avg() << " ms"
                      << " std=" << stats.stddev() << " ms"
                      << " min=" << stats.minv
                      << " max=" << stats.maxv
                      << " (~" << (1000.0 / stats.avg()) << " Hz)"
                      << "\n";
            stats = {}; // reset
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    nvmlShutdown();
    std::cout << "Done (printed two stats blocks).\n";
    return 0;
}
