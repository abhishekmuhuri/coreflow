#include "coreflow/scheduler.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

using coreflow::Policy;
using coreflow::Scheduler;
using Clock = std::chrono::steady_clock;

namespace {
constexpr int width = 960, height = 640, limit = 300;
using Image = std::vector<int>;

void render_row(Image& image, int y) {
    const double cy = (y - height / 2) * 3.0 / width;
    for (int x = 0; x < width; ++x) {
        const double cx = x * 3.0 / width - 2.1;
        double a = 0, b = 0;
        int n = 0;
        while (a * a + b * b <= 4 && n < limit) {
            double next = a * a - b * b + cx;
            b = 2 * a * b + cy;
            a = next;
            ++n;
        }
        image[y * width + x] = n;
    }
}

void save(const Image& image) {
    std::ofstream out("mandelbrot.ppm", std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "P6\n" << width << ' ' << height << "\n255\n";
    for (int n : image) {
        double t = n == limit ? 0 : 1.0 - 4.0 / (4.0 + n);
        out.put(static_cast<unsigned char>(255 * t * t));
        out.put(static_cast<unsigned char>(225 * t));
        out.put(static_cast<unsigned char>(255 * 4 * t * (1 - t)));
    }
}

struct Sample {
    double ms;
    std::size_t steals;
};

Sample measure(Scheduler* pool, Image& image, const Image& expected, bool live) {
    std::vector<Sample> samples;
    for (int trial = 0; trial < 6; ++trial) {
        std::fill(image.begin(), image.end(), -1);
        auto before = pool ? pool->steals() : 0;
        auto cpu_start = live ? std::clock() : 0;
        auto start = Clock::now();
        if (pool) {
            for (int y = 0; y < height; ++y)
                pool->submit([&, y] { render_row(image, y); });
            pool->wait_idle();
        } else {
            for (int y = 0; y < height; ++y) render_row(image, y);
        }
        std::chrono::duration<double, std::milli> elapsed = Clock::now() - start;
        if (live) {
            // On Linux the process clock adds up CPU time across all threads.
            const double cpu_seconds = double(std::clock() - cpu_start) / CLOCKS_PER_SEC;
            const double seconds = std::chrono::duration<double>(elapsed).count();
            std::cerr << "\rFrame " << trial + 1 << "/6   CPU " << std::fixed
                      << std::setprecision(0) << 100 * cpu_seconds / seconds
                      << "%     " << std::flush;
        }
        if (image != expected) throw std::runtime_error("render differs from serial output");
        if (trial > 0) samples.push_back({elapsed.count(), pool ? pool->steals() - before : 0});
    }
    if (live) std::cerr << "\r                          \r";
    std::ranges::sort(samples, {}, &Sample::ms);
    return samples[samples.size() / 2];
}
} // namespace

int main(int argc, char** argv) try {
    unsigned max_workers = std::max(1u, std::thread::hardware_concurrency());
    bool pin = false, live = false;
    if (argc > 1) {
        std::string_view arg(argv[1]);
        auto end = arg.data() + arg.size();
        auto [ptr, error] = std::from_chars(arg.data(), end, max_workers);
        for (int i = 2; i < argc; ++i) {
            std::string_view option(argv[i]);
            if (option == "--pin") pin = true;
            else if (option == "--live") live = true;
            else throw std::invalid_argument("expected --pin or --live");
        }
        if (error != std::errc{} || ptr != end || !max_workers || max_workers > 1024) {
            std::cerr << "Usage: benchmark [max_workers (1-1024) [--pin] [--live]]\n";
            return 1;
        }
    }

    Image expected(width * height), image(width * height);
    for (int y = 0; y < height; ++y) render_row(expected, y);
    auto baseline = measure(nullptr, image, expected, live);
    std::cout << "policy       workers        ms    speedup    steals\n"
              << std::fixed << std::setprecision(2);
    auto print = [&](const char* name, unsigned workers, Sample sample) {
        std::cout << std::left << std::setw(12) << name << std::right << std::setw(8)
                  << workers << std::setw(10) << sample.ms << std::setw(10)
                  << baseline.ms / sample.ms << 'x' << std::setw(9) << sample.steals << '\n';
    };
    print("serial", 1, baseline);
    for (unsigned n = 1; ; n = std::min(2 * n, max_workers)) {
        for (auto policy : {Policy::shared_queue, Policy::work_stealing}) {
            Scheduler pool(n, policy, pin);
            print(policy == Policy::shared_queue ? "shared" : "stealing", n,
                  measure(&pool, image, expected, live));
        }
        if (n == max_workers) break;
    }
    save(image);
    std::cout << "Saved mandelbrot.ppm\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
