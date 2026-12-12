// SVG output of a laid-out CDC schematic (no Qt).

#include "schematic/Schematic.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

namespace opencdc::schematic {

namespace {

std::string esc(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

const char* statusColor(cdc::AnalysisStatus s) {
    switch (s) {
        case cdc::AnalysisStatus::Safe: return "#167449";
        case cdc::AnalysisStatus::NeedsReview: return "#8a6400";
        case cdc::AnalysisStatus::PotentialRisk: return "#a64a00";
        case cdc::AnalysisStatus::Violation: return "#d02020";
    }
    return "#000000";
}

constexpr const char* kPalette[] = {"#cfe2ff", "#d8f0d0", "#ffe0c0", "#ecd8f5",
                                    "#fff3b8", "#c8eeee", "#f8d0dc", "#e2e2c8"};

std::string_view baseClock(std::string_view name) {
    return name.substr(0, name.find(' '));
}

} // namespace

SvgRenderer::SvgRenderer(const cdc::CdcResult& result) : result_(result) {
    // Clock colors follow alphabetical order over the whole result.
    std::set<std::string_view> distinct;
    for (const auto& path : result.paths)
        for (const auto* clock : {&path.srcClockName, &path.dstClockName})
            if (!clock->empty() && clock->front() != '(')
                distinct.insert(baseClock(*clock));
    clocks_.assign(distinct.begin(), distinct.end());
}

std::string SvgRenderer::render(const Schematic& s) const {
    // Assign colors for any other clocks in drawing order, separately for each SVG.
    std::map<std::string_view, const char*> additionalColors;
    const auto fill = [&](const Node& n) -> std::string {
        if (n.kind == NodeKind::Logic || n.clock.empty())
            return "#f0f0f0";
        const auto base = baseClock(n.clock);
        const auto known = std::ranges::lower_bound(clocks_, base);
        if (known != clocks_.end() && *known == base) {
            const auto index = static_cast<std::size_t>(known - clocks_.begin());
            return kPalette[index % std::size(kPalette)];
        }
        const auto next = clocks_.size() + additionalColors.size();
        return additionalColors.try_emplace(base, kPalette[next % std::size(kPalette)]).first->second;
    };

    const auto* focus = s.focusPath < result_.paths.size() && !s.paths.empty() ? &result_.paths[s.focusPath] : nullptr;
    const double margin = 22;
    const bool singleStageReview = focus && focus->singleStageReviewRequired;
    const auto* observed = focus ? result_.observedOutputFor(*focus) : nullptr;
    const auto outputLine = observed ? observedOutputLabel(*observed) : std::string{};
    const auto* readers = focus ? result_.internalReadersFor(*focus) : nullptr;
    const auto readerLine = readers ? internalReaderSummary(*readers) : std::string{};
    const auto equivalentLine = readers ? equivalentControlSummary(*readers) : std::string{};
    const auto* resetLimit = focus ? result_.resetRecognitionLimitFor(*focus) : nullptr;
    const auto* dataLimit = focus ? result_.dataRecognitionLimitFor(*focus) : nullptr;
    const auto limitLine = resetLimit ? resetRecognitionSummary(*resetLimit) : dataLimit ? dataRecognitionSummary(*dataLimit) : std::string{};
    const double titleH = focus ? 58 + (singleStageReview ? 22 : 0) + (observed ? 22 : 0) + (readers ? 22 : 0) + (equivalentLine.empty() ? 0 : 22) + ((resetLimit || dataLimit) ? 22 : 0) + (s.qualifierTraceIncomplete ? 22 : 0) : 28;
    const auto clockLine = focus ? "Launch " + focus->srcClockName + "  →  Capture " + focus->dstClockName : s.title;
    const double evidenceWidth = focus ? 7.0 * static_cast<double>(
        20 + pathStatusLabel(focus->reviewStatus()).size() + clock::toString(focus->relation).size() +
        pathEvidenceLabel(focus->syncStatus).size()) : 0.0;
    const double reviewWidth = singleStageReview ? 7.0 * static_cast<double>(cdc::kSingleStageReviewReason.size()) : 0.0;
    const double width = std::max({s.width, s.qualifierTraceIncomplete ? 450.0 : 0.0, static_cast<double>(clockLine.size()) * 8.4, evidenceWidth, reviewWidth, 7.0 * static_cast<double>(outputLine.size()), 7.0 * static_cast<double>(readerLine.size()), 7.0 * static_cast<double>(equivalentLine.size()), 7.0 * static_cast<double>(limitLine.size())}) + 2 * margin;
    const double height = s.height + titleH + 2 * margin;
    std::ostringstream o;
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << num(width) << "\" height=\"" << num(height)
      << "\" viewBox=\"0 0 " << num(width) << " " << num(height)
      << "\" role=\"img\" font-family=\"system-ui,sans-serif\" font-size=\"12\">\n";
    o << "<title>" << esc(s.title) << "</title>\n";
    o << "<rect width=\"" << num(width) << "\" height=\"" << num(height) << "\" rx=\"8\" fill=\"#f7f9fc\"/>\n";
    o << "<text x=\"" << num(margin) << "\" y=\"30\" font-size=\"16\" font-weight=\"700\" fill=\"#24344d\">" << esc(clockLine)
      << "</text>\n";
    if (focus) {
        o << "<text x=\"" << num(margin) << "\" y=\"52\" fill=\"#45566e\">Path #" << s.focusPath
          << " · <tspan font-weight=\"700\" fill=\"" << statusColor(focus->reviewStatus()) << "\">"
          << pathStatusLabel(focus->reviewStatus()) << "</tspan> · " << clock::toString(focus->relation)
          << " · " << pathEvidenceLabel(focus->syncStatus) << "</text>\n";
        if (singleStageReview)
            o << "<text x=\"" << num(margin) << "\" y=\"74\" fill=\"#7b5c0b\">"
              << esc(cdc::kSingleStageReviewReason) << "</text>\n";
        if (observed)
            o << "<text x=\"" << num(margin) << "\" y=\"" << (singleStageReview ? 96 : 74)
              << "\" fill=\"#45566e\">" << esc(outputLine) << "</text>\n";
        if (readers)
            o << "<text x=\"" << num(margin) << "\" y=\"" << 74 + (singleStageReview ? 22 : 0) + (observed ? 22 : 0)
              << "\" fill=\"#45566e\">" << esc(readerLine) << "</text>\n";
        if (!equivalentLine.empty())
            o << "<text x=\"" << num(margin) << "\" y=\"" << 96 + (singleStageReview ? 22 : 0) + (observed ? 22 : 0)
              << "\" fill=\"#45566e\">" << esc(equivalentLine) << "</text>\n";
        if (resetLimit || dataLimit)
            o << "<text x=\"" << num(margin) << "\" y=\"" << 74 + (singleStageReview ? 22 : 0) + (observed ? 22 : 0) + (readers ? 22 : 0) + (equivalentLine.empty() ? 0 : 22)
              << "\" fill=\"#7b5c0b\">" << esc(limitLine) << "</text>\n";
        if (s.qualifierTraceIncomplete)
            o << "<text x=\"" << num(margin) << "\" y=\"" << num(titleH - 6)
              << "\" fill=\"#7b5c0b\">Control trace incomplete: bounded dependency examples only.</text>\n";
        o << "<path d=\"M" << num(margin) << "," << num(titleH + 9) << " H" << num(width - margin)
          << "\" stroke=\"#d5deea\"/>\n";
    }
    o << "<g transform=\"translate(" << num((width - s.width) / 2) << "," << num(margin + titleH) << ")\">\n";

    const auto focusedEdge = [&](const Edge& e) {
        return std::ranges::find(e.paths, s.focusPath) != e.paths.end();
    };
    const auto drawEdge = [&](const Edge& e, bool selected) {
        if (!e.detail.empty())
            o << "<g><title>" << esc(e.detail) << "</title>\n";
        std::string color = "#444444";
        std::string dash;
        double strokeWidth = 1.5;
        switch (e.kind) {
            case EdgeKind::Path:
                if (focus)
                    color = statusColor(focus->reviewStatus());
                strokeWidth = selected ? 3.4 : 1.4;
                break;
            case EdgeKind::Chain: break;
            case EdgeKind::Output:
                color = focus ? statusColor(focus->reviewStatus()) : "#24344d";
                strokeWidth = 2.6;
                break;
            case EdgeKind::Reader:
                color = focus ? statusColor(focus->reviewStatus()) : "#24344d";
                strokeWidth = 2.2;
                dash = "6,4";
                break;
            case EdgeKind::Qualifier:
                color = "#1f5fbf";
                dash = "6,4";
                break;
            case EdgeKind::Reconvergence:
                color = "#8e3fb0";
                dash = "8,3,2,3";
                break;
        }
        if (!selected)
            color = "#a0adbf";
        std::string d = "M" + num(e.points.front().x) + "," + num(e.points.front().y);
        for (std::size_t i = 1; i < e.points.size(); ++i) {
            const auto& a = e.points[i - 1];
            const auto& b = e.points[i];
            const double dx = (b.x - a.x) * 0.5;
            d += " C" + num(a.x + dx) + "," + num(a.y) + " " + num(b.x - dx) + "," + num(b.y) + " " + num(b.x) + "," +
                 num(b.y);
        }
        if (selected && (e.kind == EdgeKind::Path || e.kind == EdgeKind::Output))
            o << "<path d=\"" << d << "\" fill=\"none\" stroke=\"white\" stroke-width=\"7\"/>\n";
        o << "<path class=\"edge\" data-focus=\"" << (selected ? "true" : "false") << "\" d=\"" << d
          << "\" fill=\"none\" stroke=\"" << color << "\" stroke-width=\"" << num(strokeWidth) << "\""
          << (dash.empty() ? "" : " stroke-dasharray=\"" + dash + "\"") << "/>\n";
        const auto& tip = e.points.back();
        const auto& before = e.points[e.points.size() - 2];
        const double dir = tip.x >= before.x ? 1.0 : -1.0;
        const double tailX = tip.x - dir * 9.0;
        o << "<polygon points=\"" << num(tip.x) << "," << num(tip.y) << " "
          << num(tailX) << "," << num(tip.y - 4.5) << " " << num(tailX) << "," << num(tip.y + 4.5)
          << "\" fill=\"" << color << "\"/>\n";
        if (!e.label.empty() && selected)
            o << "<text x=\"" << num(e.points.front().x + dir * 6) << "\" y=\"" << num(e.points.front().y - 6)
              << "\" text-anchor=\"" << (dir > 0 ? "start" : "end")
              << "\" font-size=\"11\" fill=\"#24344d\" stroke=\"white\" stroke-width=\"3\" paint-order=\"stroke\">"
              << esc(e.label) << "</text>\n";
        if (!e.detail.empty())
            o << "</g>\n";
    };
    for (const auto& e : s.edges)
        if (!focusedEdge(e))
            drawEdge(e, false);
    for (const auto& e : s.edges)
        if (focusedEdge(e))
            drawEdge(e, true);

    for (const auto& n : s.nodes) {
        if (n.kind == NodeKind::Dummy)
            continue;
        const auto role = endpointLabel(n, focus);
        const bool selected = !focus || std::ranges::find(n.paths, s.focusPath) != n.paths.end();
        std::string stroke = selected ? "#24344d" : "#a0adbf";
        double sw = 1.2;
        std::string dash;
        if (!role.empty()) {
            if (n.kind == NodeKind::Output || n.kind == NodeKind::Reader)
                stroke = selected ? statusColor(n.status) : "#a0adbf";
            else if (n.name == focus->dstName)
                stroke = statusColor(focus->reviewStatus());
            sw = 2.6;
        }
        else if (n.roles & kReconvergence) {
            stroke = selected ? "#8e3fb0" : "#a0adbf";
            sw = 1.8;
            dash = " stroke-dasharray=\"6,3\"";
        }
        o << "<g class=\"node\"><title>" << esc(n.detail) << "</title>\n";
        const std::string common = "fill=\"" + fill(n) + "\" stroke=\"" + stroke + "\" stroke-width=\"" + num(sw) +
                                   "\"" + dash;
        switch (n.kind) {
            case NodeKind::Logic:
                o << "<rect x=\"" << num(n.x) << "\" y=\"" << num(n.y) << "\" width=\"" << num(n.w) << "\" height=\""
                  << num(n.h) << "\" rx=\"" << num(n.h / 2.5) << "\" " << common << "/>\n";
                break;
            case NodeKind::Input:
            case NodeKind::Output:
            case NodeKind::BlackBox:
                o << "<polygon points=\"" << num(n.x) << "," << num(n.y) << " " << num(n.x + n.w - 12) << ","
                  << num(n.y) << " " << num(n.x + n.w) << "," << num(n.y + n.h / 2) << " " << num(n.x + n.w - 12)
                  << "," << num(n.y + n.h) << " " << num(n.x) << "," << num(n.y + n.h) << "\" " << common << "/>\n";
                break;
            case NodeKind::Memory:
                o << "<rect x=\"" << num(n.x + 5) << "\" y=\"" << num(n.y - 5) << "\" width=\"" << num(n.w)
                  << "\" height=\"" << num(n.h) << "\" fill=\"" << fill(n) << "\" stroke=\"#505050\"/>\n";
                [[fallthrough]];
            default:
                o << "<rect x=\"" << num(n.x) << "\" y=\"" << num(n.y) << "\" width=\"" << num(n.w) << "\" height=\""
                  << num(n.h) << "\" " << common << "/>\n";
                if (n.kind != NodeKind::Memory)
                    o << "<polyline points=\"" << num(n.x) << "," << num(n.y + n.h - 13) << " " << num(n.x + 8) << ","
                      << num(n.y + n.h - 7) << " " << num(n.x) << "," << num(n.y + n.h - 1)
                      << "\" fill=\"none\" stroke=\"#505050\"/>\n";
                break;
        }
        const double cx = n.x + n.w / 2;
        const bool clocked = !n.clock.empty() && n.kind != NodeKind::Logic;
        if (!role.empty())
            o << "<text x=\"" << num(cx) << "\" y=\"" << num(n.y + 14)
              << "\" font-size=\"10\" font-weight=\"700\" fill=\"" << stroke
              << "\" text-anchor=\"middle\">" << role << "</text>\n";
        const double nameY = n.y + n.h / 2 + (role.empty() && clocked ? -2 : 4);
        o << "<text x=\"" << num(cx) << "\" y=\"" << num(nameY) << "\" fill=\""
          << (selected ? "#24344d" : "#45566e") << "\""
          << (role.empty() ? "" : " font-weight=\"700\"") << " text-anchor=\"middle\">" << esc(n.label) << "</text>\n";
        if (clocked)
            o << "<text x=\"" << num(cx) << "\" y=\"" << num(n.y + n.h - 5)
              << "\" text-anchor=\"middle\" font-size=\"10\" fill=\"#45566e\">" << esc(n.clock) << "</text>\n";
        if (n.kind == NodeKind::Reader && !clocked)
            o << "<text x=\"" << num(cx) << "\" y=\"" << num(n.y + n.h - 5)
              << "\" text-anchor=\"middle\" font-size=\"10\" fill=\"#45566e\">clock unresolved</text>\n";
        if (n.kind == NodeKind::Output)
            o << "<text x=\"" << num(cx) << "\" y=\"" << num(n.y + n.h - 5)
              << "\" text-anchor=\"middle\" font-size=\"10\" fill=\"" << stroke << "\">"
              << esc(outputStageLabel(n.observedStages)) << "</text>\n";
        o << "</g>\n";
    }
    o << "</g>\n</svg>\n";
    return o.str();
}

std::string toSvg(const Schematic& s, const cdc::CdcResult& result) {
    return SvgRenderer(result).render(s);
}

} // namespace opencdc::schematic
