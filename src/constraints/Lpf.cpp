#include "constraints/Lpf.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <locale>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <vector>

namespace opencdc::constraints {

namespace {

std::string upper(std::string_view text) {
    std::string s(text);
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

struct Word {
    std::string text;
    bool quoted = false;
};

struct Statement {
    std::vector<Word> words;
    std::uint32_t line = 1;
    bool terminated = false;
};

bool portDelayPreference(std::string_view key) {
    return key == "INPUT_SETUP" || key == "CLOCK_TO_OUT";
}

bool startsTimingPreference(const std::string& key) {
    return key == "FREQUENCY" || key == "PERIOD" || key == "BLOCK" || portDelayPreference(key);
}

bool definesBus(const Statement& s) {
    return s.words.size() >= 2 && !s.words[0].quoted && !s.words[1].quoted &&
           upper(s.words[0].text) == "DEFINE" && upper(s.words[1].text) == "BUS";
}

/// Statements end with ';'; '#' and '//' start a comment to the end of the line.
std::vector<Statement> statements(std::string_view t) {
    std::vector<Statement> out;
    Statement cur;
    std::uint32_t line = 1;
    std::uint32_t lastWordLine = 0;
    std::size_t i = 0;
    const auto flush = [&](bool terminated) {
        if (!cur.words.empty()) {
            cur.terminated = terminated;
            out.push_back(std::move(cur));
        }
        cur = {};
    };
    while (i < t.size()) {
        const char c = t[i];
        if (c == '\n') {
            ++line;
            ++i;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c == '#' || (c == '/' && i + 1 < t.size() && t[i + 1] == '/')) {
            while (i < t.size() && t[i] != '\n')
                ++i;
            continue;
        }
        if (c == ';') {
            flush(true);
            ++i;
            continue;
        }
        Word w;
        bool closed = true;
        if (c == '"') {
            w.quoted = true;
            ++i;
            while (i < t.size() && t[i] != '"' && t[i] != '\n' && t[i] != '\r')
                w.text += t[i++];
            closed = i < t.size() && t[i] == '"';
            if (closed)
                ++i;
        }
        else if (c == '=') {
            w.text += t[i++];
        }
        else {
            while (i < t.size() && !std::isspace(static_cast<unsigned char>(t[i])) &&
                   t[i] != ';' && t[i] != '"' && t[i] != '=')
                w.text += t[i++];
        }
        // A new timing preference on its own line can follow a complete
        // clause whose terminator was lost. Retain both source locations.
        if (!w.quoted && line > lastWordLine && cur.words.size() >= 2 &&
            (startsTimingPreference(upper(w.text)) || upper(w.text) == "DEFINE")) {
            const auto head = upper(cur.words.front().text);
            const auto count = cur.words.size();
            const bool completePrefix = head == "BLOCK"
                ? upper(cur.words[1].text) != "PATH" || (count >= 5 && (count - 2) % 3 == 0)
                : (count >= 3 && startsTimingPreference(head)) ||
                      (definesBus(cur) && count >= 3 && count % 2 == 1);
            if (completePrefix)
                flush(false);
        }
        if (cur.words.empty())
            cur.line = line;
        cur.words.push_back(std::move(w));
        lastWordLine = line;
        if (!closed)
            flush(false);
    }
    flush(false);
    return out;
}

/// "{name}" for a Tcl word: braces keep brackets and '$' literal.
std::string braced(const std::string& s) { return "{" + s + "}"; }

std::optional<double> number(std::string_view token) {
    std::istringstream input{std::string(token)};
    input.imbue(std::locale::classic());
    double value = 0;
    input >> std::noskipws >> value;
    if (input.fail() || !input.eof() || !std::isfinite(value))
        return std::nullopt;
    return value;
}

struct Quantity {
    double value;
    std::string unit;
    std::size_t words;
};

std::optional<Quantity> quantity(std::span<const Word> words) {
    if (words.empty() || words.front().quoted)
        return std::nullopt;
    const std::string_view token = words.front().text;
    auto split = token.size();
    while (split > 0 && std::isalpha(static_cast<unsigned char>(token[split - 1])))
        --split;
    const auto value = number(token.substr(0, split));
    if (!value)
        return std::nullopt;
    if (split < token.size())
        return Quantity{*value, upper(token.substr(split)), 1};
    if (words.size() < 2 || words[1].quoted)
        return std::nullopt;
    return Quantity{*value, upper(words[1].text), 2};
}

std::optional<double> timeScale(std::string_view unit) {
    if (unit == "NS") return 1.0;
    if (unit == "PS") return 1e-3;
    if (unit == "US") return 1e3;
    if (unit == "FS") return 1e-6;
    if (unit == "MS") return 1e6;
    return std::nullopt;
}

std::optional<double> periodNs(const Quantity& timing, bool frequency) {
    if (timing.value <= 0)
        return std::nullopt;
    double value = 0;
    if (!frequency) {
        if (const auto scale = timeScale(timing.unit))
            value = timing.value * *scale;
    }
    else if (timing.unit == "MHZ") value = 1e3 / timing.value;
    else if (timing.unit == "KHZ") value = 1e6 / timing.value;
    else if (timing.unit == "HZ") value = 1e9 / timing.value;
    else if (timing.unit == "GHZ") value = 1.0 / timing.value;
    return std::isfinite(value) && value > 0 ? std::optional(value) : std::nullopt;
}

bool timingOptions(std::span<const Word> words) {
    bool parAdjustment = false;
    bool holdMargin = false;
    while (!words.empty()) {
        if (words.front().quoted)
            return false;
        const auto option = upper(words.front().text);
        words = words.subspan(1);
        if (option == "PAR_ADJ" && !parAdjustment && !words.empty() && !words.front().quoted &&
            number(words.front().text)) {
            parAdjustment = true;
            words = words.subspan(1);
        }
        else if (option == "HOLD_MARGIN" && !holdMargin) {
            const auto margin = quantity(words);
            if (!margin || !timeScale(margin->unit))
                return false;
            holdMargin = true;
            words = words.subspan(margin->words);
        }
        else {
            return false;
        }
    }
    return true;
}

std::string text(double v) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s.precision(12);
    s << v;
    return s.str();
}

/// An endpoint of BLOCK PATH: PORT, CELL or CLKNET "name".
std::optional<std::string> endpoint(std::string_view kind, std::string name) {
    if (name.empty())
        return std::nullopt;
    if (kind == "PORT")
        return "[get_ports " + braced(name) + "]";
    if (kind == "CELL" || kind == "COMP") {
        // Diamond can spell a cell as "reg1/" in a BLOCK PATH preference.
        if (name.ends_with('/'))
            name.pop_back();
        if (name.empty())
            return std::nullopt;
        return "[get_cells " + braced(name) + "]";
    }
    if (kind == "CLKNET") {
        return "[get_clocks -of_objects [get_nets " + braced(name) + "]]";
    }
    return std::nullopt;
}

bool waypointName(std::string_view name) {
    // The SDC query must receive one selector, never a list or an option.
    return !name.empty() && !name.starts_with('-') && name.find_first_of("{}\\ \t\r\n\v\f") == std::string_view::npos;
}

std::optional<std::string> portDelay(std::span<const Word> words, bool input) {
    const auto takeKeyword = [&](std::string_view keyword) {
        if (words.empty() || words.front().quoted || upper(words.front().text) != keyword)
            return false;
        words = words.subspan(1);
        return true;
    };
    const auto takeTime = [&]() -> std::optional<double> {
        const auto q = quantity(words);
        if (!q)
            return std::nullopt;
        const auto scale = timeScale(q->unit);
        if (!scale)
            return std::nullopt;
        words = words.subspan(q->words);
        const double value = q->value * *scale;
        return std::isfinite(value) ? std::optional(value) : std::nullopt;
    };

    (void)takeKeyword("PORT");
    if (words.empty() || !waypointName(words.front().text) ||
        (!words.front().quoted && (upper(words.front().text) == "GROUP" || upper(words.front().text) == "ALLPORTS")))
        return std::nullopt;
    const auto port = braced(words.front().text);
    words = words.subspan(1);
    const bool explicitDelay = takeKeyword(input ? "INPUT_DELAY" : "OUTPUT_DELAY");
    if (!input && !explicitDelay)
        (void)takeKeyword("MAX");
    const auto setup = takeTime();
    if (!setup)
        return std::nullopt;
    std::optional<double> hold;
    if (takeKeyword(input ? "HOLD" : "MIN")) {
        hold = takeTime();
        if (!hold)
            return std::nullopt;
    }
    const bool clkPort = takeKeyword("CLKPORT");
    if (!clkPort && !takeKeyword("CLKNET"))
        return std::nullopt;
    (void)takeKeyword("=");
    const auto exactClockName = [](const Word& word) {
        return waypointName(word.text) && word.text.find_first_of("*?") == std::string::npos;
    };
    if (words.empty() || !exactClockName(words.front()))
        return std::nullopt;
    const auto clockTarget = std::string(clkPort ? "[get_ports " : "[get_nets ") + braced(words.front().text) + "]";
    words = words.subspan(1);
    const auto clock = "[get_clocks -of_objects " + clockTarget + "]";
    const std::string command = input ? "set_input_delay" : "set_output_delay";
    const auto target = " [get_ports " + port + "]";
    std::string prefix, maximum;
    if (words.empty()) {
        // Direct setup and clock-to-out describe the FPGA's share of the period.
        maximum = explicitDelay ? text(*setup)
            : "[expr {[get_property PERIOD " + clock + "] - (" + text(*setup) + ")}]";
        prefix = command + " -clock " + clock + " -reference_pin " + clockTarget;
    } else {
        if (input || explicitDelay || !takeKeyword("CLKOUT") || !takeKeyword("PORT") ||
            words.size() != 1 || !exactClockName(words.front()))
            return std::nullopt;
        // A source-synchronous MAX/MIN bounds data arrival relative to the
        // clock output edge. It does not use the direct PERIOD - MAX conversion.
        maximum = text(-*setup);
        prefix = command + " -lpf_launch_clock " + clockTarget + " -reference_pin [get_ports " +
            braced(words.front().text) + "]";
    }
    auto sdc = prefix + " -max " + maximum + target;
    if (hold)
        sdc += "; " + prefix + " -min " + text(-*hold) + target;
    return sdc;
}

} // namespace

bool isLpfFile(std::string_view fileName) {
    if (fileName.size() < 4)
        return false;
    return upper(std::string(fileName.substr(fileName.size() - 4))) == ".LPF";
}

bool isLdcFile(std::string_view fileName) {
    return fileName.size() >= 4 && upper(fileName.substr(fileName.size() - 4)) == ".LDC";
}

std::string lpfToSdc(std::string_view input, const std::string& fileName, DiagnosticSink& sink) {
    const auto stmts = statements(input);
    std::uint32_t lines = 1;
    for (const char c : input)
        lines += c == '\n' ? 1U : 0U;
    std::vector<std::string> out(lines + 1);
    std::map<std::string, int> ignored; // timing preferences that are not used
    const auto emit = [&](std::uint32_t line, std::string cmd) {
        auto& slot = out[std::min<std::size_t>(line, out.size() - 1)];
        slot += (slot.empty() ? "" : "; ") + cmd;
    };
    const auto warn = [&](const Statement& s, std::string msg) {
        sink.report({"CON-LPF-PARSE", Severity::Warning, std::move(msg), {fileName, s.line, 0}, {}});
    };
    // Collect local declarations before emitting any block, so an invalid
    // or duplicate definition cannot leave part of the bus active.
    std::map<std::string, std::string, std::less<>> buses;
    for (const auto& s : stmts) {
        if (!definesBus(s))
            continue;
        const auto bus = s.words.size() > 2 ? s.words[2].text : std::string();
        if (!waypointName(bus)) {
            warn(s, "DEFINE BUS: expected a bus name and at least one NET member");
            continue;
        }
        const auto [definition, inserted] = buses.try_emplace(bus);
        if (!inserted) {
            definition->second.clear();
            warn(s, "DEFINE BUS: duplicate definition of '" + bus + "'");
            continue;
        }
        bool valid = s.terminated && s.words.size() >= 5 && s.words.size() % 2 == 1;
        std::string members;
        for (std::size_t i = 3; valid && i + 1 < s.words.size(); i += 2) {
            const auto& member = s.words[i + 1].text;
            valid = !s.words[i].quoted && upper(s.words[i].text) == "NET" && waypointName(member) &&
                    member.find_first_of("*?") == std::string::npos;
            if (valid)
                members += (members.empty() ? "" : " ") + member;
        }
        if (valid)
            definition->second = std::move(members);
        else
            warn(s, "DEFINE BUS: expected a semicolon-terminated list of NET names for '" + bus + "'");
    }
    static const std::vector<std::string> kTiming = {
        "MULTICYCLE", "MAXDELAY", "CLKSKEWDIFF", "MAXSKEW", "PROHIBIT_PATH",
        "HOLD_MARGIN", "OFFSET", "PROPDELAY", "DEFINE"};
    for (const auto& s : stmts) {
        if (definesBus(s))
            continue;
        const std::string head = upper(s.words[0].text);
        const auto word = [&](std::size_t k) -> std::string { return k < s.words.size() ? s.words[k].text : ""; };
        const auto key = [&](std::size_t k) { return upper(word(k)); };
        if (!s.terminated && startsTimingPreference(head)) {
            warn(s, head + ": incomplete preference; expected a terminating semicolon and closed target name");
            continue;
        }
        if (portDelayPreference(head)) {
            if (auto delay = portDelay(std::span(s.words).subspan(1), head == "INPUT_SETUP"))
                emit(s.line, std::move(*delay));
            else
                warn(s, head + ": expected a named port, delay values, and an explicit CLKPORT or CLKNET"
                               " reference; source-synchronous MAX/MIN can also name a CLKOUT PORT");
            continue;
        }
        if (head == "FREQUENCY" || head == "PERIOD") {
            const bool freq = head == "FREQUENCY";
            const std::string kind = key(1);
            if (kind != "PORT" && kind != "NET") {
                // FREQUENCY 100 MHZ: a default for unconstrained clocks, not a clock
                ++ignored[head + (kind.empty() ? "" : " " + (number(word(1)) ? std::string("(global)") : kind))];
                continue;
            }
            const auto words = std::span(s.words);
            const auto timing = words.size() > 3 ? quantity(words.subspan(3)) : std::nullopt;
            const auto p = timing ? periodNs(*timing, freq) : std::nullopt;
            if (word(2).empty() || !p || !timingOptions(words.subspan(3 + timing->words))) {
                warn(s, head + ": invalid clock target, value, unit or timing options");
                continue;
            }
            const std::string name = word(2);
            emit(s.line, "create_clock -name " + braced(name) + " -period " + text(*p) + " " +
                             (kind == "PORT" ? "[get_ports " : "[get_nets ") + braced(name) + "]");
            continue;
        }
        if (head == "BLOCK") {
            const std::string what = key(1);
            if (what == "RESETPATHS" || what == "ASYNCPATHS" || what == "JTAGPATHS")
                continue; // paths from asynchronous inputs, resets, JTAG: not timed by CDC analysis either
            if (what == "BUS") {
                const auto bus = word(2);
                if (s.words.size() != 3 || !waypointName(bus)) {
                    warn(s, "BLOCK BUS: expected one bus name");
                    continue;
                }
                if (const auto def = buses.find(bus); def != buses.end() && !def->second.empty()) {
                    emit(s.line, "set_false_path -through [get_nets " + std::string(kLpfBusQueryOption) + " " +
                                     braced(bus) + " " + braced(def->second) + "]");
                }
                else {
                    warn(s, "BLOCK BUS: '" + bus + "' needs one complete DEFINE BUS in this LPF file");
                }
                continue;
            }
            if (what == "NET") {
                const auto name = word(2);
                if (s.words.size() != 3 || !waypointName(name))
                    warn(s, "BLOCK NET: expected one net name or pattern");
                else
                    emit(s.line, "set_false_path -through [get_nets " + braced(name) + "]");
                continue;
            }
            if (what == "COMP") {
                auto cell = word(2);
                const auto pin = word(4);
                if (cell.ends_with('/'))
                    cell.pop_back();
                if (s.words.size() != 5 || !waypointName(cell) || key(3) != "PIN" || s.words[3].quoted ||
                    !waypointName(pin) || cell.find_first_of("*?") != std::string::npos ||
                    pin.find_first_of("/*?") != std::string::npos)
                    warn(s, "BLOCK COMP: expected one component name followed by PIN and one pin name");
                else
                    emit(s.line, "set_false_path -through [get_pins " + braced(cell + "/" + pin) + "]");
                continue;
            }
            if (what == "PATH") {
                // BLOCK PATH FROM <kind> "a" TO <kind> "b" (either side may be missing)
                std::string from, to;
                bool fromClock = false;
                bool toClock = false;
                bool ok = true;
                for (std::size_t k = 2; k < s.words.size() && ok; k += 3) {
                    const std::string dir = key(k);
                    const std::string kind = key(k + 1);
                    const auto e = k + 2 < s.words.size() && (dir == "FROM" || dir == "TO")
                                       ? endpoint(kind, word(k + 2))
                                       : std::nullopt;
                    auto& side = dir == "FROM" ? from : to;
                    if (e && side.empty()) {
                        side = *e;
                        (dir == "FROM" ? fromClock : toClock) = kind == "CLKNET";
                    }
                    else {
                        ok = false;
                    }
                }
                if (!ok || (from.empty() && to.empty())) {
                    warn(s, "BLOCK PATH: expected at most one FROM and one TO with a named PORT, CELL or CLKNET");
                    continue;
                }
                if (!from.empty() && !to.empty() && fromClock != toClock) {
                    warn(s, "BLOCK PATH: a CLKNET endpoint can only be paired with another CLKNET endpoint");
                    continue;
                }
                emit(s.line, "set_false_path" + (from.empty() ? std::string() : " -from " + from) +
                                 (to.empty() ? std::string() : " -to " + to));
                continue;
            }
            if (what == "INTERCLOCKDOMAIN") {
                warn(s, "BLOCK INTERCLOCKDOMAIN PATHS is not read: clock pairs keep the relation found by the "
                        "analysis (declare the unrelated clocks with BLOCK PATH FROM CLKNET ... TO CLKNET ...)");
                continue;
            }
            ++ignored["BLOCK " + what];
            continue;
        }
        if (std::ranges::find(kTiming, head) != kTiming.end()) {
            ++ignored[head];
            continue;
        }
        // physical and device preferences (LOCATE, IOBUF, SYSCONFIG, COMMERCIAL, BANK, USE, UGROUP, ...)
    }
    if (!ignored.empty()) {
        std::vector<std::string> notes;
        for (const auto& [k, n] : ignored)
            notes.push_back(k + (n > 1 ? " (x" + std::to_string(n) + ")" : ""));
        sink.report({"CON-LPF-IGNORED", Severity::Info,
                     "timing preferences not used by the CDC analysis: " + std::to_string(ignored.size()) + " kind(s)",
                     {fileName, 0, 0}, std::move(notes)});
    }
    std::string sdc;
    for (std::size_t l = 1; l < out.size(); ++l) {
        sdc += out[l];
        sdc += '\n';
    }
    return sdc;
}

} // namespace opencdc::constraints
