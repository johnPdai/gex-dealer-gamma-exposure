// gex_batch — daily GEX history from a folder of chain snapshots (multithreaded).
//
// usage: gex_batch <chain_dir> <out.csv> [--r 0.04] [--q 0.0] [--threads N]
//
// Writes one row per chain file, sorted by session date:
//   session_date,spot,total_gex,gex_0dte,gex_le7d,zero_gamma,zero_gamma_pct,
//   call_wall,put_wall,rows_used,file
// gex_0dte = contracts expiring on the session date; gex_le7d = expiring within 7 days.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <vector>

#include "gex/gex.hpp"

namespace fs = std::filesystem;
using namespace gex;

namespace {

struct DayResult {
    std::string session_date, file, error;
    double spot = NAN, total = NAN, gex_0dte = NAN, gex_le7d = NAN;
    std::optional<double> zero_gamma, call_wall, put_wall;
    int rows_used = 0;
};

// "# session_date=YYYY-MM-DD" if present, else the first date found in the file name
// (QQQ_2025-08-29.csv or QQQ_20250829_0945.csv).
std::string session_date_of(const Chain& c, const fs::path& p) {
    const std::string d = c.meta_or("session_date", "");
    if (!d.empty()) return d;
    const std::string stem = p.stem().string();
    std::smatch m;
    if (std::regex_search(stem, m, std::regex(R"((\d{4})-(\d{2})-(\d{2}))"))) return m.str(0);
    if (std::regex_search(stem, m, std::regex(R"((\d{4})(\d{2})(\d{2}))")))
        return m.str(1) + "-" + m.str(2) + "-" + m.str(3);
    return "";
}

DayResult process(const fs::path& path, const GexParams& base) {
    DayResult r;
    r.file = path.filename().string();
    try {
        const Chain c = load_chain_csv(path.string());
        r.session_date = session_date_of(c, path);
        const GexReport rep = compute_gex(c, base);
        r.spot = rep.spot;
        r.total = rep.total;
        r.zero_gamma = rep.zero_gamma;
        r.call_wall = rep.call_wall;
        r.put_wall = rep.put_wall;
        r.rows_used = rep.rows_used;

        GexParams p0 = base;
        p0.only_expiration = r.session_date;
        r.gex_0dte = total_gex_at(c, c.spot, p0);

        GexParams p7 = base;
        p7.max_t_years = 7.0 / 365.0;
        r.gex_le7d = total_gex_at(c, c.spot, p7);
    } catch (const std::exception& e) {
        r.error = e.what();
    }
    return r;
}

std::string fmt(std::optional<double> x, const char* f = "%.4f") {
    if (!x) return "";
    char buf[64];
    std::snprintf(buf, sizeof buf, f, *x);
    return buf;
}

void usage() {
    std::cerr << "usage: gex_batch <chain_dir> <out.csv> [--r RATE] [--q DIVYIELD] [--threads N]\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) { usage(); return 1; }
    const fs::path dir = argv[1];
    const std::string out_path = argv[2];
    GexParams params;
    unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (i + 1 >= argc) { usage(); return 1; }
        if (a == "--r") params.r = std::stod(argv[++i]);
        else if (a == "--q") params.q = std::stod(argv[++i]);
        else if (a == "--threads") threads = static_cast<unsigned>(std::max(1, std::stoi(argv[++i])));
        else { usage(); return 1; }
    }

    std::vector<fs::path> files;
    try {
        for (const auto& e : fs::directory_iterator(dir))
            if (e.is_regular_file() && e.path().extension() == ".csv") files.push_back(e.path());
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) { std::cerr << "no .csv files in " << dir << "\n"; return 1; }

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<DayResult> results(files.size());
    std::atomic<std::size_t> next{0};
    auto worker = [&] {
        for (std::size_t i; (i = next.fetch_add(1)) < files.size();) results[i] = process(files[i], params);
    };
    threads = std::min<unsigned>(threads, static_cast<unsigned>(files.size()));
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) pool.emplace_back(worker);
    for (auto& th : pool) th.join();
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    std::sort(results.begin(), results.end(), [](const DayResult& a, const DayResult& b) {
        return a.session_date < b.session_date;
    });

    std::ofstream out(out_path);
    if (!out) { std::cerr << "cannot write " << out_path << "\n"; return 1; }
    out << "session_date,spot,total_gex,gex_0dte,gex_le7d,zero_gamma,zero_gamma_pct,"
           "call_wall,put_wall,rows_used,file\n";
    int errors = 0;
    for (const auto& r : results) {
        if (!r.error.empty()) {
            ++errors;
            std::cerr << "skip " << r.file << ": " << r.error << "\n";
            continue;
        }
        std::optional<double> zpct;
        if (r.zero_gamma) zpct = 100.0 * (*r.zero_gamma / r.spot - 1.0);
        char nums[256];
        std::snprintf(nums, sizeof nums, "%.4f,%.6e,%.6e,%.6e", r.spot, r.total, r.gex_0dte, r.gex_le7d);
        out << r.session_date << "," << nums << "," << fmt(r.zero_gamma) << "," << fmt(zpct) << ","
            << fmt(r.call_wall, "%.2f") << "," << fmt(r.put_wall, "%.2f") << "," << r.rows_used << ","
            << r.file << "\n";
    }
    std::printf("%zu files, %d errors, %u threads, %.2f s -> %s\n", files.size(), errors, threads,
                secs, out_path.c_str());
    return errors == 0 ? 0 : 2;
}
