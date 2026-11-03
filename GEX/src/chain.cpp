#include "gex/chain.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace gex {

namespace {

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::vector<std::string> split(const std::string& line, char sep) {
    std::vector<std::string> out;
    std::string field;
    std::istringstream ss(line);
    while (std::getline(ss, field, sep)) out.push_back(trim(field));
    return out;
}

}  // namespace

Chain load_chain_csv(const std::string& path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("cannot open " + path);

    Chain chain;
    std::string line;
    bool header_seen = false;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty()) continue;
        if (line[0] == '#') {
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = trim(line.substr(1, eq - 1));
            const std::string val = trim(line.substr(eq + 1));
            chain.meta[key] = val;
            if (key == "underlying") chain.underlying = val;
            else if (key == "asof") chain.asof = val;
            else if (key == "spot") chain.spot = std::stod(val);
            continue;
        }
        if (!header_seen) {  // column header line
            header_seen = true;
            continue;
        }
        const auto cols = split(line, ',');
        if (cols.size() < 7) { ++chain.skipped_lines; continue; }
        try {
            OptionRow row;
            row.expiration = cols[0];
            row.t_years = std::stod(cols[1]);
            row.strike = std::stod(cols[2]);
            if (cols[3] == "C" || cols[3] == "c") row.type = OptionType::Call;
            else if (cols[3] == "P" || cols[3] == "p") row.type = OptionType::Put;
            else { ++chain.skipped_lines; continue; }
            row.open_interest = std::stod(cols[4]);
            row.iv = std::stod(cols[5]);
            row.volume = std::stod(cols[6]);
            chain.rows.push_back(row);
        } catch (const std::exception&) {
            ++chain.skipped_lines;
        }
    }
    if (chain.spot <= 0.0) throw std::runtime_error("no '# spot=' line in " + path);
    return chain;
}

}  // namespace gex
