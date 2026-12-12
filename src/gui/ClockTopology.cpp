#include "engine/AnalysisSession.h"
#include "engine/Acceptance.h"
#include "gui/ClockTopology.h"

#include "core/PathUtil.h"
#include "core/Version.h"
#include "gui/ColumnSizing.h"
#include "gui/ReportExport.h"
#include "gui/SchematicView.h"

#include <QAbstractItemView>
#include <QClipboard>
#include <QComboBox>
#include <QCompleter>
#include <QFileDialog>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGuiApplication>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTextBoundaryFinder>
#include <QTextLayout>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QXmlStreamWriter>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <ostream>
#include <ranges>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace opencdc::gui {

namespace {

constexpr double kWidth = 244;
constexpr double kHeight = 100;
constexpr double kFindingsHeight = 22;
constexpr double kBlackBoxLabelHeight = 20;
constexpr double kBlackBoxLabelBottom = 10;
constexpr double kColumn = 316;
constexpr double kRowGap = 22;
constexpr double kMargin = 20;
constexpr double kInset = 13;
constexpr int kClockNameWidth = static_cast<int>(kWidth - 2 * kInset);
constexpr int kKindSize = 12;
constexpr int kNameSize = 16;
constexpr int kDetailSize = 13;
constexpr int kFindingBadgeSize = 12;
constexpr double kKindBaseline = 22;
constexpr double kTimingBaseline = 85;
constexpr double kFindingBadgeTop = 94;
constexpr double kFindingBadgeHeight = 20;
constexpr double kTreeNameNoteHeight = 18;
constexpr double kTreeNameTwoColumnWidth = 900;
constexpr double kContextHeader = 26;
constexpr double kContextColumnBaseline = -8;
constexpr std::size_t kFlowsPerPage = 16;
constexpr double kFlowCanvasTop = 12;
constexpr double kFlowSvgTop = 42;
constexpr double kFlowHeight = 62;
constexpr double kFlowPitch = kFlowHeight + 14;
constexpr double kFlowGap = 232;
constexpr double kFlowCaptureX = kMargin + kWidth + kFlowGap;
constexpr double kFlowWidth = kFlowCaptureX + kWidth + kMargin;
constexpr double kFlowMetadataPitch = 21;
constexpr double kFlowTextWidth = kFlowWidth - 2 * kMargin - 4;
constexpr double kFlowStrokeWidth = 2.8;
constexpr double kArrowHeadDepth = 9;
constexpr double kArrowHeadHalfHeight = 4.5;
constexpr double kReviewDashLength = 8.4;
constexpr double kReviewDashGap = 4.2;
constexpr int kClockIdRole = Qt::UserRole + 1;
constexpr int kFamilyOverview = 2;
constexpr int kOverviewCountRole = Qt::UserRole;
constexpr int kOverviewTimingColumn = 2;
constexpr int kOverviewViolationsColumn = 3;
constexpr int kOverviewReviewColumn = 4;
constexpr int kOverviewMatchColumn = 5;
constexpr int kOverviewBlackBoxColumn = 6;
constexpr int kOverviewDriverColumn = 7;
constexpr int kFlowBoundsRole = 1;
constexpr double kCardOutline = 1.7;
constexpr double kFocusedOutline = 3.4;
constexpr double kSourceChainWidth = 8;
constexpr double kFlowSelectionOutline = 2.6;
constexpr auto kUnknownPeriodsLink = "clock-unknown-periods";
constexpr auto kViolationsLink = "clock-violations";
constexpr auto kReviewLink = "clock-review";

constexpr auto kInk = "#1d2d45";
constexpr auto kDetail = "#4c5e76";
constexpr auto kKnown = "#225f8f";
constexpr auto kReview = "#963f14";
constexpr auto kViolation = "#a02537";
constexpr auto kEdge = "#29668c";
constexpr auto kTrunk = "#788ba1";
constexpr auto kCanvas = "#f7f9fc";
constexpr auto kKnownFill = "#edf5fc";
constexpr auto kDerivedFill = "#ffffff";
constexpr auto kReviewFill = "#fff1df";
constexpr auto kViolationFill = "#fce8eb";
constexpr auto kSourceChain = "#a1c9ee";

struct TreeContour {
    struct Range { double top; double bottom; };

    // Store the shallowest column last so a single-child branch can extend it without copying.
    std::vector<Range> columns;
    double origin = 0;

    double append(TreeContour child) {
        if (columns.empty()) {
            *this = std::move(child);
            return 0;
        }

        const auto shared = std::min(columns.size(), child.columns.size());
        double offset = -std::numeric_limits<double>::infinity();
        for (std::size_t depth = 0; depth < shared; ++depth)
            offset = std::max(offset, atDepth(depth).bottom + kRowGap - child.atDepth(depth).top);
        const double shiftedOrigin = origin + offset;
        const double shift = shiftedOrigin - child.origin;

        // Keep the longer contour and modify only the columns both branches occupy.
        if (child.columns.size() > columns.size()) {
            for (std::size_t depth = 0; depth < shared; ++depth)
                child.atDepth(depth).top = atDepth(depth).top - offset;
            child.origin = shiftedOrigin;
            *this = std::move(child);
        } else {
            for (std::size_t depth = 0; depth < shared; ++depth)
                atDepth(depth).bottom = child.atDepth(depth).bottom + offset;
        }
        return shift;
    }

    void addParent(double center, double height) {
        columns.push_back({center - origin - height / 2, center - origin + height / 2});
    }

    [[nodiscard]] double top() const { return origin + std::ranges::min(columns, {}, &Range::top).top; }

private:
    [[nodiscard]] Range& atDepth(std::size_t depth) { return columns[columns.size() - 1 - depth]; }
};

QRectF flowSelectionBounds(const QRectF& row) {
    return row.adjusted(-3, -3, 3, 3);
}

QPainterPath tracePath(std::span<const QPolygonF> routes) {
    QPainterPath path;
    for (const auto& route : routes) {
        path.moveTo(route.front());
        for (qsizetype i = 1; i < route.size(); ++i)
            path.lineTo(route[i]);
    }
    return path;
}

QGraphicsPathItem* addSourceChain(QGraphicsScene& scene, std::span<const QPolygonF> routes) {
    auto* item = scene.addPath(tracePath(routes),
                              QPen(QColor(kSourceChain), kSourceChainWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    item->setZValue(-1);
    item->setAcceptedMouseButtons(Qt::NoButton);
    return item;
}

QRectF flowRowBounds(double top, std::size_t row) {
    return {kMargin, top + static_cast<double>(row) * kFlowPitch, kFlowWidth - 2 * kMargin, kFlowHeight};
}

QRectF highlightedFlowBounds(std::size_t row) {
    constexpr double outline = kFlowSelectionOutline / 2;
    return flowSelectionBounds(flowRowBounds(kFlowCanvasTop, row)).adjusted(-outline, -outline, outline, outline);
}

void paintFlowSelection(QGraphicsRectItem& row, bool selected) {
    const auto rect = row.data(kFlowBoundsRole).toRectF();
    row.setRect(selected ? flowSelectionBounds(rect) : rect);
    row.setPen(selected ? QPen(QColor(kKnown), kFlowSelectionOutline) : QPen(Qt::NoPen));
    row.setBrush(selected ? QColor(kKnownFill) : QColor(Qt::transparent));
}

ClockFlowKey reverseFlowKey(const ClockFlowKey& key) {
    return {key.capture, key.launch, false};
}

QString str(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QString coordinate(double value) {
    return QString::number(value, 'f', 1);
}

QPolygonF arrowHead(QPointF to) {
    return QPolygonF{to, to + QPointF(-kArrowHeadDepth, -kArrowHeadHalfHeight),
                    to + QPointF(-kArrowHeadDepth, kArrowHeadHalfHeight)};
}

QFont diagramFont(int pixels, bool bold = false) {
    QFont font(QStringLiteral("Arial"));
    font.setPixelSize(pixels);
    font.setBold(bold);
    return font;
}

QStringList nameLines(const QString& name, const QFont& font) {
    const QFontMetrics metrics(font);
    if (metrics.horizontalAdvance(name) <= kClockNameWidth)
        return {name};
    QTextLayout layout(name, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    auto line = layout.createLine();
    line.setLineWidth(kClockNameWidth);
    const auto split = line.textLength();
    layout.endLayout();
    return {name.first(split).trimmed(),
            metrics.elidedText(name.sliced(split).trimmed(), Qt::ElideMiddle, kClockNameWidth)};
}

QStringList wrapSvgText(const QString& text, const QFont& font, double width) {
    QTextLayout layout(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    QStringList lines;
    for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        lines << text.sliced(line.textStart(), line.textLength());
    }
    layout.endLayout();
    return lines;
}

bool clockNameSeparator(QChar c) {
    return QStringView(u"./|:").contains(c);
}

QString distinguishingPart(const QString& name, qsizetype prefix, qsizetype suffix, const QFontMetrics& metrics) {
    auto first = prefix;
    auto last = name.size() - suffix;
    while (first > 0 && !clockNameSeparator(name[first - 1]))
        --first;
    while (last < name.size() && !clockNameSeparator(name[last]))
        ++last;
    const auto abbreviated = [&](qsizetype start, qsizetype end) {
        return (start > 0 ? QStringLiteral("…") : QString{}) + name.sliced(start, end - start) +
            (end < name.size() ? QStringLiteral("…") : QString{});
    };
    const auto segment = abbreviated(first, last);
    if (metrics.horizontalAdvance(segment) <= kClockNameWidth)
        return segment;

    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, name);
    graphemes.setPosition(prefix);
    first = graphemes.isAtBoundary() ? prefix : graphemes.toPreviousBoundary();
    graphemes.setPosition(name.size() - suffix);
    last = graphemes.isAtBoundary() ? graphemes.position() : graphemes.toNextBoundary();
    return metrics.elidedText(abbreviated(first, last), Qt::ElideMiddle, kClockNameWidth);
}

std::vector<QStringList> clockCardLabels(std::span<const QString> names) {
    const auto font = diagramFont(kNameSize, true);
    const QFontMetrics metrics(font);
    std::vector<QStringList> labels;
    labels.reserve(names.size());
    for (const auto& name : names)
        labels.push_back(nameLines(name, font));
    const auto groups = [&] {
        std::map<QStringList, std::vector<std::size_t>> result;
        for (std::size_t i = 0; i < labels.size(); ++i)
            result[labels[i]].push_back(i);
        return result;
    };
    bool hadCollisions = false;
    for (const auto& [label, indices] : groups()) {
        if (indices.size() < 2)
            continue;
        hadCollisions = true;
        const auto& reference = names[indices.front()];
        auto prefix = reference.size();
        auto suffix = reference.size();
        auto shortest = reference.size();
        for (const auto i : indices) {
            const auto& name = names[i];
            shortest = std::min(shortest, name.size());
            const auto left = std::mismatch(reference.cbegin(), reference.cend(), name.cbegin(), name.cend()).first;
            const auto right = std::mismatch(reference.crbegin(), reference.crend(), name.crbegin(), name.crend()).first;
            prefix = std::min<qsizetype>(prefix, left - reference.cbegin());
            suffix = std::min<qsizetype>(suffix, right - reference.crbegin());
        }
        suffix = std::min(suffix, shortest - prefix);
        for (const auto i : indices) {
            const auto& name = names[i];
            auto& lines = labels[i];
            lines.front() = distinguishingPart(name, prefix, suffix, metrics);
            auto leaf = name.size();
            while (leaf > 0 && !clockNameSeparator(name[leaf - 1]))
                --leaf;
            if (lines.size() > 1 && leaf > 0 && leaf < name.size())
                lines.back() = metrics.elidedText(name.sliced(leaf).trimmed(), Qt::ElideLeft, kClockNameWidth);
        }
    }
    if (!hadCollisions)
        return labels;
    // A very long differentiating segment may still elide identically. Show the clock ID in that case.
    for (const auto& [label, indices] : groups()) {
        if (indices.size() < 2)
            continue;
        for (const auto i : indices) {
            const auto index = QStringLiteral("#%1").arg(i);
            if (labels[i].size() == 1) {
                labels[i].append(index);
            } else {
                const auto suffix = QStringLiteral("  ") + index;
                labels[i].back() = metrics.elidedText(label.back(), Qt::ElideLeft,
                    kClockNameWidth - metrics.horizontalAdvance(suffix)) + suffix;
            }
        }
    }
    return labels;
}

double nameBaseline(const QStringList& lines, qsizetype i) {
    return lines.size() == 1 ? 55 : 45 + 19 * static_cast<double>(i);
}

std::pair<QString, QString> cardColors(bool review, bool root) {
    return {
        QString::fromLatin1(review ? kReview : kKnown),
        QString::fromLatin1(review ? kReviewFill : root ? kKnownFill : kDerivedFill),
    };
}

QString textNumber(double value) {
    return QString::number(value, 'g', 5);
}

QString directionAnchor(std::size_t index) {
    return QStringLiteral("direction-%1").arg(index + 1);
}

QStringList coverageGaps(const engine::AnalysisResult* result, QStringList* links = nullptr,
                         QStringList* codes = nullptr) {
    if (links)
        links->clear();
    if (codes)
        codes->clear();
    const auto linkedGap = [&](const QString& text, const QString& code = {}) {
        if (links)
            links->push_back(QStringLiteral("<a href=\"%1\">%2</a>")
                .arg(code.isEmpty() ? QStringLiteral("coverage") : QStringLiteral("coverage-finding:") + code,
                     text.toHtmlEscaped()));
        if (codes && !code.isEmpty())
            codes->push_back(code);
    };
    QStringList gaps;
    if (result) {
        if (!result->cdc) {
            gaps << QObject::tr("CDC analysis unavailable");
            linkedGap(gaps.back());
        }
        for (const auto& finding : engine::evaluateAcceptance(*result).blockers) {
            using Section = engine::AcceptanceFinding::Section;
            if (finding.section != Section::None && finding.section != Section::IncompleteStages) {
                gaps << QObject::tr("%1 (%2)").arg(QString::fromUtf8(finding.message.data(),
                                         static_cast<qsizetype>(finding.message.size()))).arg(finding.count);
                linkedGap(gaps.back(), QString::fromUtf8(finding.code.data(), static_cast<qsizetype>(finding.code.size())));
            }
        }
    }
    return gaps;
}

QString analysisOrigin(const engine::AnalysisResult& result) {
    return QObject::tr("Project %1 · Top %2 · Analyzed %3 · OpenCDC %4")
        .arg(result.project.name.empty() ? QObject::tr("Unnamed") : str(result.project.name),
             result.project.top.empty() ? QObject::tr("Inferred") : str(result.project.top),
             result.startedAtUtc.empty() ? QObject::tr("Time unavailable") : str(result.startedAtUtc),
             QString::fromLatin1(kVersionString));
}

// Preserve the diagram geometry and add a footer in the same SVG viewport.
QByteArray withReportFooter(const QByteArray& drawing, const QStringList& gaps, const QString& origin = {}) {
    if (gaps.isEmpty() && origin.isEmpty())
        return drawing;
    QXmlStreamReader input(drawing);
    if (!input.readNextStartElement() || input.name() != QLatin1StringView("svg"))
        return {};
    const auto attributes = input.attributes();
    const auto box = attributes.value(QLatin1StringView("viewBox")).toString().split(' ', Qt::SkipEmptyParts);
    if (box.size() != 4)
        return {};
    const QRectF bounds(box[0].toDouble(), box[1].toDouble(), box[2].toDouble(), box[3].toDouble());
    if (bounds.width() <= 2 * kMargin || bounds.height() <= 0)
        return {};
    const auto lines = gaps.isEmpty() ? QStringList{} : wrapSvgText(gaps.join(QStringLiteral(" · ")), diagramFont(kDetailSize),
                                   bounds.width() - 2 * kMargin - 2 * kInset);
    const auto heading = wrapSvgText(gaps.isEmpty() ? QObject::tr("Analysis origin") : QObject::tr("Incomplete analysis coverage · Project-wide counts"),
                                    diagramFont(kDetailSize, true), bounds.width() - 2 * kMargin - 2 * kInset);
    const auto advice = gaps.isEmpty() ? QStringList{} : wrapSvgText(QObject::tr("Only analyzed connections are shown. Review unchecked scope in the project report."),
                                   diagramFont(kDetailSize), bounds.width() - 2 * kMargin - 2 * kInset);
    const auto originLines = origin.isEmpty() ? QStringList{} :
        wrapSvgText(origin, diagramFont(kDetailSize), bounds.width() - 2 * kMargin - 2 * kInset);
    const double footerHeight = 40 + static_cast<double>(heading.size() + lines.size() + advice.size() + originLines.size()) * 20;
    QByteArray output;
    QXmlStreamWriter xml(&output);
    xml.writeStartElement(QStringLiteral("svg"));
    xml.writeDefaultNamespace(QStringLiteral("http://www.w3.org/2000/svg"));
    for (const auto& a : attributes) {
        if (a.name() == QLatin1StringView("viewBox"))
            xml.writeAttribute(a.name().toString(), QStringLiteral("%1 %2 %3 %4")
                .arg(coordinate(bounds.x()), coordinate(bounds.y()), coordinate(bounds.width()),
                     coordinate(bounds.height() + footerHeight)));
        else if (a.name() == QLatin1StringView("height"))
            xml.writeAttribute(a.name().toString(), coordinate(bounds.height() + footerHeight));
        else
            xml.writeAttribute(a.name().toString(), a.value().toString());
    }
    int depth = 1;
    while (!input.atEnd()) {
        input.readNext();
        if (input.isStartElement())
            ++depth;
        else if (input.isEndElement()) {
            --depth;
            if (depth == 0) {
                xml.writeStartElement(QStringLiteral("g"));
                xml.writeAttribute(QStringLiteral("class"), gaps.isEmpty() ? QStringLiteral("analysis-origin-notice")
                                                                          : QStringLiteral("project-coverage-notice"));
                xml.writeAttribute(QStringLiteral("data-origin-y"), coordinate(bounds.bottom()));
                xml.writeAttribute(QStringLiteral("data-height"), coordinate(footerHeight));
                xml.writeStartElement(QStringLiteral("rect"));
                xml.writeAttribute(QStringLiteral("x"), coordinate(bounds.left() + kMargin));
                xml.writeAttribute(QStringLiteral("y"), coordinate(bounds.bottom() + 8));
                xml.writeAttribute(QStringLiteral("width"), coordinate(bounds.width() - 2 * kMargin));
                xml.writeAttribute(QStringLiteral("height"), coordinate(footerHeight - 16));
                xml.writeAttribute(QStringLiteral("rx"), QStringLiteral("7"));
                xml.writeAttribute(QStringLiteral("fill"), gaps.isEmpty() ? QStringLiteral("#edf5fc") : QStringLiteral("#fff2cc"));
                xml.writeEndElement();
                const auto text = [&](const QString& value, double y, bool bold, bool source = false) {
                    xml.writeStartElement(QStringLiteral("text"));
                    xml.writeAttribute(QStringLiteral("x"), coordinate(bounds.left() + kMargin + kInset));
                    xml.writeAttribute(QStringLiteral("y"), coordinate(y));
                    xml.writeAttribute(QStringLiteral("fill"), gaps.isEmpty() ? QStringLiteral("#1d2d45") : QStringLiteral("#593900"));
                    if (source)
                        xml.writeAttribute(QStringLiteral("class"), QStringLiteral("analysis-origin"));
                    xml.writeAttribute(QStringLiteral("font-family"), QStringLiteral("Arial,sans-serif"));
                    xml.writeAttribute(QStringLiteral("font-size"), QString::number(kDetailSize));
                    if (bold)
                        xml.writeAttribute(QStringLiteral("font-weight"), QStringLiteral("700"));
                    xml.writeCharacters(value);
                    xml.writeEndElement();
                };
                double y = bounds.bottom() + 30;
                for (const auto& line : heading) {
                    text(line, y, true);
                    y += 20;
                }
                for (const auto& paragraph : {lines, advice})
                    for (const auto& line : paragraph) {
                        text(line, y, false);
                        y += 20;
                    }
                for (const auto& line : originLines) {
                    text(line, y, false, true);
                    y += 20;
                }
                xml.writeEndElement();
                xml.writeEndElement();
                break;
            }
        }
        xml.writeCurrentToken(input);
    }
    return input.hasError() || depth != 0 ? QByteArray{} : output;
}

class DiagramSvg {
public:
    DiagramSvg() : xml_(&bytes_) {
        xml_.setAutoFormatting(true);
        xml_.writeStartElement(QStringLiteral("svg"));
        xml_.writeDefaultNamespace(QStringLiteral("http://www.w3.org/2000/svg"));
    }

    DiagramSvg(QRectF bounds, const QString& title, const QString& description) : DiagramSvg() {
        attr(QStringLiteral("viewBox"), QStringLiteral("%1 %2 %3 %4")
             .arg(coordinate(bounds.x()), coordinate(bounds.y()), coordinate(bounds.width()), coordinate(bounds.height())));
        attr(QStringLiteral("width"), coordinate(bounds.width()));
        attr(QStringLiteral("height"), coordinate(bounds.height()));
        // Keep the intrinsic size for import while letting standalone previews fit both axes.
        attr(QStringLiteral("style"), QStringLiteral("max-width:100%;max-height:100%;height:auto"));
        xml_.writeTextElement(QStringLiteral("title"), title);
        xml_.writeTextElement(QStringLiteral("desc"), description);
        rect(bounds, QString::fromLatin1(kCanvas), QStringLiteral("none"));
    }

    void startGroup(const QString& title, const QString& id = {}) {
        xml_.writeStartElement(QStringLiteral("g"));
        if (!id.isEmpty())
            attr(QStringLiteral("id"), id);
        xml_.writeTextElement(QStringLiteral("title"), title);
    }

    void endGroup() { xml_.writeEndElement(); }

    void rect(QRectF bounds, const QString& fill, const QString& stroke, double outline = kCardOutline,
              const QString& cssClass = {}) {
        xml_.writeStartElement(QStringLiteral("rect"));
        attr(QStringLiteral("x"), coordinate(bounds.x()));
        attr(QStringLiteral("y"), coordinate(bounds.y()));
        attr(QStringLiteral("width"), coordinate(bounds.width()));
        attr(QStringLiteral("height"), coordinate(bounds.height()));
        attr(QStringLiteral("rx"), QStringLiteral("7"));
        attr(QStringLiteral("fill"), fill);
        attr(QStringLiteral("stroke"), stroke);
        if (!cssClass.isEmpty())
            attr(QStringLiteral("class"), cssClass);
        if (stroke != QStringLiteral("none"))
            attr(QStringLiteral("stroke-width"), coordinate(outline));
        xml_.writeEndElement();
    }

    void text(const QString& value, QPointF baseline, int size, const char* color, bool bold = false,
              const QString& cssClass = {}) {
        startText(baseline, size, color, bold, cssClass);
        xml_.writeCharacters(value);
        xml_.writeEndElement();
    }

    void wrappedText(const QStringList& lines, QPointF baseline, double pitch, int size, const char* color,
                     bool bold, const QString& cssClass) {
        // Some native SVG renderers lay out positioned tspans on a single line.
        // Separate text elements preserve each baseline, with one group per logical label.
        const bool multiline = lines.size() > 1;
        if (multiline) {
            xml_.writeStartElement(QStringLiteral("g"));
            if (!cssClass.isEmpty())
                attr(QStringLiteral("class"), cssClass);
            xml_.setAutoFormatting(false);
        }
        for (const auto& line : lines) {
            startText(baseline, size, color, bold, multiline ? QString{} : cssClass);
            attr(QStringLiteral("xml:space"), QStringLiteral("preserve"));
            xml_.writeCharacters(line);
            xml_.writeEndElement();
            baseline.ry() += pitch;
        }
        if (multiline) {
            xml_.writeEndElement();
            xml_.setAutoFormatting(true);
        }
    }

    void line(QLineF points, const char* color, double width, bool dashed = false) {
        xml_.writeStartElement(QStringLiteral("line"));
        attr(QStringLiteral("x1"), coordinate(points.x1()));
        attr(QStringLiteral("y1"), coordinate(points.y1()));
        attr(QStringLiteral("x2"), coordinate(points.x2()));
        attr(QStringLiteral("y2"), coordinate(points.y2()));
        attr(QStringLiteral("stroke"), QString::fromLatin1(color));
        attr(QStringLiteral("stroke-width"), coordinate(width));
        if (dashed)
            attr(QStringLiteral("stroke-dasharray"),
                 coordinate(kReviewDashLength) + QLatin1Char(' ') + coordinate(kReviewDashGap));
        xml_.writeEndElement();
    }

    void arrow(QPointF to, const char* color) {
        xml_.writeStartElement(QStringLiteral("polygon"));
        attr(QStringLiteral("points"), points(arrowHead(to)));
        attr(QStringLiteral("fill"), QString::fromLatin1(color));
        xml_.writeEndElement();
    }

    void highlightSourceChain(const QPolygonF& route, const QString& cssClass = {}) {
        xml_.writeStartElement(QStringLiteral("polyline"));
        attr(QStringLiteral("points"), points(route));
        attr(QStringLiteral("fill"), QStringLiteral("none"));
        attr(QStringLiteral("stroke"), QString::fromLatin1(kSourceChain));
        attr(QStringLiteral("stroke-width"), coordinate(kSourceChainWidth));
        attr(QStringLiteral("stroke-linecap"), QStringLiteral("round"));
        attr(QStringLiteral("stroke-linejoin"), QStringLiteral("round"));
        if (!cssClass.isEmpty())
            attr(QStringLiteral("class"), cssClass);
        xml_.writeEndElement();
    }

    [[nodiscard]] QByteArray finish() {
        xml_.writeEndElement();
        return bytes_;
    }

private:
    [[nodiscard]] static QString points(const QPolygonF& polygon) {
        QStringList coords;
        for (const auto& point : polygon)
            coords << coordinate(point.x()) + ',' + coordinate(point.y());
        return coords.join(' ');
    }

    void startText(QPointF baseline, int size, const char* color, bool bold, const QString& cssClass) {
        xml_.writeStartElement(QStringLiteral("text"));
        attr(QStringLiteral("x"), coordinate(baseline.x()));
        attr(QStringLiteral("y"), coordinate(baseline.y()));
        attr(QStringLiteral("fill"), QString::fromLatin1(color));
        attr(QStringLiteral("font-family"), QStringLiteral("Arial,sans-serif"));
        attr(QStringLiteral("font-size"), QString::number(size));
        if (!cssClass.isEmpty())
            attr(QStringLiteral("class"), cssClass);
        if (bold)
            attr(QStringLiteral("font-weight"), QStringLiteral("700"));
    }

    void attr(const QString& name, const QString& value) { xml_.writeAttribute(name, value); }
    QByteArray bytes_;
    QXmlStreamWriter xml_;
};

class SvgClockNames {
public:
    explicit SvgClockNames(double width, std::size_t columns = 1)
        : width_(width), columns_(columns), columnStride_((width + kColumnGap) / static_cast<double>(columns)) {}

    static QString shortenedLabel(const QString& clock, const QStringList& cardLabel) {
        const auto shortened = std::ranges::any_of(cardLabel, [](const QString& line) {
            return line.contains(QChar(0x2026));
        });
        return shortened && !(cardLabel.size() == 1 && cardLabel.front() == clock)
            ? cardLabel.join(QChar(' ')) : QString{};
    }

    void add(const QString& clock, const QStringList& cardLabel, const QString& heading = {}) {
        const auto label = shortenedLabel(clock, cardLabel);
        if (!clock.isEmpty() && !label.isEmpty() && seen_.insert(clock).second)
            addEntry(clock, heading.isEmpty() ? label : heading);
    }

    void addEntry(const QString& clock, const QString& heading) {
        const auto column = entries_.size() % columns_;
        if (column == 0) {
            previousRowsHeight_ += rowHeight_;
            rowHeight_ = 0;
        }
        const auto textWidth = columnStride_ - kColumnGap - 2 * kMargin - 4;
        auto headingLines = heading.isEmpty() ? QStringList{}
                                              : wrapSvgText(heading, diagramFont(kDetailSize, true), textWidth);
        auto lines = wrapSvgText(clock, diagramFont(kDetailSize), textWidth);
        rowHeight_ = std::max(rowHeight_, (static_cast<double>(headingLines.size() + lines.size()) + 1) * kPitch);
        entries_.push_back({std::move(headingLines), std::move(lines),
                            {static_cast<double>(column) * columnStride_, previousRowsHeight_}});
    }

    [[nodiscard]] double height() const {
        return entries_.empty() ? 0 : headingHeight() + previousRowsHeight_ + rowHeight_;
    }

    void draw(DiagramSvg& svg, QPointF bottomLeft, const QString& title,
              const QString& cssClass = QStringLiteral("full-clock-name")) const {
        if (entries_.empty())
            return;
        drawHeading(svg, bottomLeft, title);
        drawEntries(svg, bottomLeft + QPointF(0, headingHeight()), cssClass);
    }

    [[nodiscard]] static constexpr double headingHeight() { return kTitleOffset + kLabelOffset; }

    void drawHeading(DiagramSvg& svg, QPointF bottomLeft, const QString& title) const {
        const auto left = bottomLeft.x() + kMargin;
        const auto separator = bottomLeft.y() - 2;
        svg.line({left, separator, bottomLeft.x() + width_ - kMargin, separator}, kTrunk, 0.7);
        svg.text(title, {left, bottomLeft.y() + kTitleOffset}, kDetailSize + 1, kInk, true);
    }

    void drawEntries(DiagramSvg& svg, QPointF origin, const QString& cssClass = QStringLiteral("full-clock-name")) const {
        for (const auto& entry : entries_) {
            const auto baseline = origin + QPointF(kMargin, 0) + entry.offset;
            if (entry.heading.size() == 1)
                svg.text(entry.heading.front(), baseline, kDetailSize, kInk, true);
            else if (entry.heading.size() > 1)
                svg.wrappedText(entry.heading, baseline, kPitch, kDetailSize, kInk, true, {});
            const auto nameBaseline = baseline + QPointF(0, static_cast<double>(entry.heading.size()) * kPitch);
            svg.wrappedText(entry.lines, nameBaseline, kPitch, kDetailSize, kDetail, false, cssClass);
        }
    }

private:
    struct Entry { QStringList heading; QStringList lines; QPointF offset; };
    static constexpr double kPitch = 18;
    static constexpr double kTitleOffset = 15;
    static constexpr double kLabelOffset = 23;
    static constexpr double kColumnGap = 16;

    double width_;
    std::size_t columns_;
    double columnStride_;
    double previousRowsHeight_ = 0;
    double rowHeight_ = 0;
    std::set<QString> seen_;
    std::vector<Entry> entries_;
};

} // namespace

const char* ClockTopology::Link::color() const {
    switch (kind) {
        case Kind::Source: return kEdge;
        case Kind::Review: return kReview;
        case Kind::Trunk: return kTrunk;
    }
    return kTrunk;
}

double ClockTopology::Link::width() const {
    return kind == Kind::Trunk ? 1.7 : 2.1;
}

QString ClockTopology::Findings::text(ClockFlowStatus status) const {
    if (status == ClockFlowStatus::Violations)
        return tr("CDC violations %1").arg(violations);
    if (status == ClockFlowStatus::Review)
        return tr("CDC review %1").arg(review);
    return tr("CDC violations %1 · CDC review %2").arg(violations).arg(review);
}

ClockTopology::Findings ClockTopology::Findings::matching(ClockFlowStatus status) const {
    return {status == ClockFlowStatus::Review ? 0 : violations,
            status == ClockFlowStatus::Violations ? 0 : review};
}

const char* ClockTopology::Findings::color(ClockFlowStatus status) const {
    const auto shown = matching(status);
    return shown.violations ? kViolation : shown.review ? kReview : kDetail;
}

QString ClockTopology::Findings::summary(ClockFlowStatus filter, SummaryStyle style) const {
    if (style == SummaryStyle::Plain)
        return text(filter);
    const auto label = [&](ClockFlowStatus status, const char* href, const char* fill) {
        const auto count = text(status).toHtmlEscaped();
        const auto ink = QString::fromLatin1(color(status));
        const bool hasFindings = matching(status).total() > 0;
        if (style == SummaryStyle::Badges) {
            if (!hasFindings)
                return count;
            return QStringLiteral("<b style='color:%1;background-color:%2'>%3</b>")
                .arg(ink, QString::fromLatin1(fill), count);
        }
        if (hasFindings)
            return QStringLiteral("<a href='%1' style='color:%2;font-weight:bold'>%3</a>")
                .arg(QString::fromLatin1(href), ink, count);
        return QStringLiteral("<b style='color:%1'>%2</b>").arg(ink, count);
    };
    if (filter == ClockFlowStatus::Violations)
        return label(ClockFlowStatus::Violations, kViolationsLink, kViolationFill);
    if (filter == ClockFlowStatus::Review)
        return label(ClockFlowStatus::Review, kReviewLink, kReviewFill);
    return tr("%1 · %2").arg(label(ClockFlowStatus::Violations, kViolationsLink, kViolationFill),
                            label(ClockFlowStatus::Review, kReviewLink, kReviewFill));
}

ClockTopology::ClockTopology(QWidget* parent)
    : QWidget(parent), familyControls_(new QWidget(this)), family_(new QComboBox(familyControls_)),
      diagram_(new QComboBox(this)), zoomControls_(new QWidget(this)), overviewToolbarSpace_(new QWidget(this)),
      clockSearchBar_(new QWidget(this)),
      clockSearch_(new QLineEdit(clockSearchBar_)), locateClock_(new QToolButton(clockSearchBar_)),
      contextView_(new QToolButton(clockSearchBar_)), treeFilter_(new QComboBox(clockSearchBar_)),
      clockChoices_(new QStandardItemModel(this)), flowFilters_(new QWidget(this)),
      flowScope_(new QComboBox(flowFilters_)), flowStatus_(new QComboBox(flowFilters_)),
      filterByEndpoint_(new QToolButton(flowFilters_)), flowSearch_(new QLineEdit(flowFilters_)),
      flowEndpoints_(new QWidget(flowFilters_)), launchSearch_(new QLineEdit(flowEndpoints_)),
      captureSearch_(new QLineEdit(flowEndpoints_)), legend_(new QLabel(this)), coverageNotice_(new QLabel(this)),
      review_(new QToolButton(this)), cdcFindings_(new QToolButton(this)), previousFlowPage_(new QToolButton(this)),
      nextFlowPage_(new QToolButton(this)), restoreFlowFilters_(new QToolButton(this)),
      scene_(new QGraphicsScene(this)), contextScene_(new QGraphicsScene(this)), canvas_(new SchematicCanvas(this)),
      familyOverviewPane_(new QWidget(this)), overviewFilters_(new QWidget(familyOverviewPane_)),
      overviewSearch_(new QLineEdit(overviewFilters_)), overviewStatus_(new QComboBox(overviewFilters_)),
      overviewMatchCount_(new QLabel(overviewFilters_)), familyOverviewTable_(new QTreeWidget(familyOverviewPane_)),
      overviewTimingTable_(new QTreeWidget(familyOverviewPane_)), openOverviewFamily_(new QToolButton(this)),
      reviewOverviewTiming_(new QToolButton(this)), reviewOverviewDrivers_(new QToolButton(this)),
      backToOverviewFamilies_(new QToolButton(this)),
      locateOverviewTimingClock_(new QToolButton(this)),
      reviewOverviewPaths_(new QToolButton(this)), reviewOverviewBlackBox_(new QToolButton(this)),
      overviewReviewMenu_(new QMenu(reviewOverviewPaths_)),
      overviewViolations_(overviewReviewMenu_->addAction(QString{})), overviewReview_(overviewReviewMenu_->addAction(QString{})),
      treeSelection_(new QWidget(this)), treeSelectionName_(new QPlainTextEdit(treeSelection_)),
      reviewClockSource_(new QToolButton(treeSelection_)), reviewClockSkips_(new QToolButton(treeSelection_)),
      selectedClockFindings_(new QToolButton(treeSelection_)),
      selectedClockFindingsMenu_(new QMenu(selectedClockFindings_)),
      selectedClockViolations_(selectedClockFindingsMenu_->addAction(QString{})),
      selectedClockReview_(selectedClockFindingsMenu_->addAction(QString{})),
      flowSelection_(new QPlainTextEdit(this)),
      export_(new QToolButton(this)), exportMenu_(new QMenu(export_)),
      exportFlowSelection_(exportMenu_->addAction(tr("Selected direction as SVG…"))),
      treeExportMenu_(new QMenu(export_)), exportFamily_(new QAction(tr("Family view as SVG…"), treeExportMenu_)),
      exportContext_(new QAction(tr("Selected clock and direct connections as SVG…"), treeExportMenu_)),
      exportOverview_(new QAction(tr("Project clock family overview as SVG…"), treeExportMenu_)),
      overviewExportMenu_(new QMenu(export_)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(3, 3, 3, 3);
    coverageNotice_->setObjectName(QStringLiteral("clockCoverageNotice"));
    coverageNotice_->setWordWrap(true);
    coverageNotice_->installEventFilter(this);
    coverageNotice_->setTextFormat(Qt::RichText);
    coverageNotice_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    coverageNotice_->setOpenExternalLinks(false);
    coverageNotice_->setStyleSheet(QStringLiteral("QLabel { color: #593900; background: #fff2cc; padding: 8px; border-radius: 4px; }"));
    coverageNotice_->setAccessibleName(tr("Analysis coverage"));
    coverageNotice_->hide();
    connect(coverageNotice_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (!result_)
            return;
        if (link == QStringLiteral("coverage"))
            emit coverageRequested();
        else if (link.startsWith(QStringLiteral("coverage-finding:"))) {
            const auto code = link.mid(17);
            if (coverageCodes_.contains(code))
                emit coverageFindingRequested(code);
        }
    });
    layout->addWidget(coverageNotice_);
    auto* bar = new QHBoxLayout;
    family_->setObjectName(QStringLiteral("clockTopologyFamily"));
    family_->setAccessibleName(tr("Clock family"));
    family_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    family_->setMinimumContentsLength(10);
    auto* familyLayout = new QHBoxLayout(familyControls_);
    familyLayout->setContentsMargins(0, 0, 0, 0);
    auto* familyLabel = new QLabel(tr("Clock family"), familyControls_);
    familyLabel->setBuddy(family_);
    familyLayout->addWidget(familyLabel);
    familyLayout->addWidget(family_, 1);
    bar->addWidget(familyControls_, 1);
    diagram_->setObjectName(QStringLiteral("clockTopologyDiagram"));
    diagram_->setAccessibleName(tr("Clock diagram"));
    diagram_->addItems({tr("Clock Tree"), tr("CDC Flows"), tr("Family Overview")});
    bar->addWidget(diagram_);

    auto* zoomLayout = new QHBoxLayout(zoomControls_);
    zoomLayout->setContentsMargins(0, 0, 0, 0);
    for (const auto& [label, tip, factor] : {std::tuple{"+", tr("Zoom in"), 1.25},
                                           std::tuple{"−", tr("Zoom out"), 1.0 / 1.25}}) {
        auto* button = new QToolButton(zoomControls_);
        button->setText(QString::fromUtf8(label));
        button->setToolTip(tip);
        zoomLayout->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, factor] { canvas_->zoomBy(factor); });
    }
    auto* fit = new QToolButton(zoomControls_);
    fit->setText(tr("Fit all"));
    fit->setToolTip(tr("Fit the diagram into the view"));
    zoomLayout->addWidget(fit);
    bar->addWidget(zoomControls_);
    openOverviewFamily_->setObjectName(QStringLiteral("openOverviewClockFamily"));
    bar->addWidget(openOverviewFamily_);
    reviewOverviewTiming_->setObjectName(QStringLiteral("reviewOverviewTiming"));
    reviewOverviewTiming_->setToolTip(tr("Show the clocks to verify in the selected family"));
    bar->addWidget(reviewOverviewTiming_);
    reviewOverviewDrivers_->setObjectName(QStringLiteral("reviewOverviewClockDrivers"));
    reviewOverviewDrivers_->setText(tr("Review drivers"));
    reviewOverviewDrivers_->setToolTip(tr("Locate clocks with unconfirmed black-box drivers in the selected family"));
    bar->addWidget(reviewOverviewDrivers_);
    reviewOverviewPaths_->setObjectName(QStringLiteral("reviewOverviewClockFamily"));
    reviewOverviewPaths_->setFocusPolicy(Qt::TabFocus);
    reviewOverviewPaths_->setToolTip(tr("Open CDC findings for the selected clock family"));
    bar->addWidget(reviewOverviewPaths_);
    reviewOverviewBlackBox_->setObjectName(QStringLiteral("reviewOverviewBlackBoxSkips"));
    reviewOverviewBlackBox_->setText(tr("Review skips"));
    reviewOverviewBlackBox_->setToolTip(tr("Open black-box connections skipped at clocks in the selected family"));
    bar->addWidget(reviewOverviewBlackBox_);
    backToOverviewFamilies_->setObjectName(QStringLiteral("backToOverviewFamilies"));
    backToOverviewFamilies_->setText(tr("Back to families"));
    bar->addWidget(backToOverviewFamilies_);
    locateOverviewTimingClock_->setObjectName(QStringLiteral("locateOverviewTimingClock"));
    locateOverviewTimingClock_->setText(tr("Locate clock"));
    locateOverviewTimingClock_->setToolTip(tr("Show the selected clock and its source chain in the complete family tree"));
    bar->addWidget(locateOverviewTimingClock_);
    export_->setText(tr("SVG…"));
    export_->setObjectName(QStringLiteral("exportClockTopology"));
    exportFlowSelection_->setObjectName(QStringLiteral("exportClockFlowSelection"));
    connect(exportFlowSelection_, &QAction::triggered, this, [this] {
        chooseSvgDestination(SvgScope::FlowSelection);
    });
    auto* exportReport = exportMenu_->addAction(tr("All matching directions as HTML with SVG…"));
    exportReport->setObjectName(QStringLiteral("exportClockFlowReport"));
    connect(exportReport, &QAction::triggered, this, [this] {
        QFileDialog save(this, tr("Export all matching directions"), QStringLiteral("cdc-flows.html"),
                         tr("HTML with SVG pages (*.html)"));
        save.setAcceptMode(QFileDialog::AcceptSave);
        save.setDefaultSuffix(QStringLiteral("html"));
        if (save.exec() == QDialog::Accepted) {
            if (const auto error = startFlowReport(save.selectedFiles().value(0)); !error.isEmpty())
                QMessageBox::warning(this, tr("Export all matching directions"), error);
        }
    });
    treeExportMenu_->addAction(exportContext_);
    exportContext_->setObjectName(QStringLiteral("exportClockContext"));
    connect(exportContext_, &QAction::triggered, this, [this] {
        chooseSvgDestination(SvgScope::ClockContext);
    });
    treeExportMenu_->addAction(exportFamily_);
    exportFamily_->setObjectName(QStringLiteral("exportWholeClockFamily"));
    connect(exportFamily_, &QAction::triggered, this, [this] {
        chooseSvgDestination(SvgScope::Diagram);
    });
    treeExportMenu_->addAction(exportOverview_);
    overviewExportMenu_->addAction(exportOverview_);
    exportOverview_->setObjectName(QStringLiteral("exportClockFamilyOverview"));
    connect(exportOverview_, &QAction::triggered, this, [this] {
        chooseSvgDestination(SvgScope::FamilyOverview);
    });
    bar->addWidget(export_);
    bar->addWidget(overviewToolbarSpace_, 1);
    layout->addLayout(bar);
    auto* clockSearchLayout = new QHBoxLayout(clockSearchBar_);
    clockSearchLayout->setContentsMargins(0, 0, 0, 0);
    clockSearch_->setObjectName(QStringLiteral("clockTopologySearch"));
    clockSearch_->setAccessibleName(tr("Find clock in any family"));
    clockSearch_->setPlaceholderText(clockSearch_->accessibleName());
    clockSearch_->setClearButtonEnabled(true);
    auto* completions = new QCompleter(clockChoices_, clockSearch_);
    completions->setCaseSensitivity(Qt::CaseInsensitive);
    completions->setFilterMode(Qt::MatchContains);
    clockSearch_->setCompleter(completions);
    locateClock_->setObjectName(QStringLiteral("locateClockTopologyMatch"));
    locateClock_->setText(tr("Locate"));
    locateClock_->setToolTip(tr("Highlight the matching clock in its family"));
    contextView_->setObjectName(QStringLiteral("clockTopologyContextView"));
    contextView_->setText(tr("Direct connections"));
    contextView_->setToolTip(tr("Show the selected clock, its direct source and its directly derived clocks"));
    treeFilter_->setObjectName(QStringLiteral("clockTreeFilter"));
    treeFilter_->setAccessibleName(tr("Clock tree filter"));
    treeFilter_->setToolTip(tr("Show clocks matching the selected filter together with their source clocks"));
    treeFilter_->addItem(tr("All clocks"), static_cast<int>(TreeFilter::AllClocks));
    treeFilter_->addItem(tr("CDC findings only"), static_cast<int>(TreeFilter::Findings));
    treeFilter_->addItem(tr("Violations only"), static_cast<int>(TreeFilter::Violations));
    treeFilter_->addItem(tr("Review only"), static_cast<int>(TreeFilter::Review));
    treeFilter_->addItem(tr("Black-box skips only"), static_cast<int>(TreeFilter::BlackBoxSkips));
    treeFilter_->addItem(tr("Unknown periods only"), static_cast<int>(TreeFilter::UnknownPeriods));
    clockSearchLayout->addWidget(clockSearch_, 1);
    clockSearchLayout->addWidget(locateClock_);
    clockSearchLayout->addWidget(contextView_);
    clockSearchLayout->addWidget(treeFilter_);
    layout->addWidget(clockSearchBar_);
    auto* filterLayout = new QVBoxLayout(flowFilters_);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    auto* filters = new QHBoxLayout;
    filterLayout->addLayout(filters);
    flowScope_->setObjectName(QStringLiteral("clockFlowScope"));
    flowScope_->setAccessibleName(tr("CDC flow scope"));
    flowScope_->addItems({tr("Selected family"), tr("Whole project")});
    filters->addWidget(flowScope_);
    flowStatus_->setObjectName(QStringLiteral("clockFlowStatus"));
    flowStatus_->setAccessibleName(tr("CDC flow status"));
    flowStatus_->addItem(tr("All findings"), static_cast<int>(ClockFlowStatus::All));
    flowStatus_->addItem(tr("Violations only"), static_cast<int>(ClockFlowStatus::Violations));
    flowStatus_->addItem(tr("Review only"), static_cast<int>(ClockFlowStatus::Review));
    filters->addWidget(flowStatus_);
    filterByEndpoint_->setObjectName(QStringLiteral("clockFlowFilterByEndpoint"));
    filterByEndpoint_->setText(tr("By endpoint"));
    filterByEndpoint_->setToolTip(tr("Filter the launch and capture clocks separately"));
    filterByEndpoint_->setCheckable(true);
    filters->addWidget(filterByEndpoint_);
    flowSearch_->setObjectName(QStringLiteral("clockFlowSearch"));
    flowSearch_->setAccessibleName(tr("Search CDC flow clocks"));
    flowSearch_->setPlaceholderText(tr("Find either clock"));
    flowSearch_->setClearButtonEnabled(true);
    filters->addWidget(flowSearch_, 1);
    filters->addStretch();
    auto* endpoints = new QHBoxLayout(flowEndpoints_);
    endpoints->setContentsMargins(0, 0, 0, 0);
    for (const auto& [field, name, labelText] :
         {std::tuple{launchSearch_, QStringLiteral("clockFlowLaunchSearch"), tr("Launch clock")},
          std::tuple{captureSearch_, QStringLiteral("clockFlowCaptureSearch"), tr("Capture clock")}}) {
        field->setObjectName(name);
        field->setAccessibleName(labelText);
        field->setClearButtonEnabled(true);
        auto* label = new QLabel(labelText, flowEndpoints_);
        label->setBuddy(field);
        endpoints->addWidget(label);
        endpoints->addWidget(field, 1);
    }
    filterLayout->addWidget(flowEndpoints_);
    layout->addWidget(flowFilters_);
    auto* overview = new QHBoxLayout;
    legend_->setObjectName(QStringLiteral("clockTopologySummary"));
    legend_->setWordWrap(true);
    legend_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    overview->addWidget(legend_, 1);
    review_->setObjectName(QStringLiteral("clockTopologyNextReview"));
    review_->setToolTip(tr("Jump to the next clock that needs timing review in this analysis"));
    overview->addWidget(review_, 0, Qt::AlignVCenter);
    cdcFindings_->setObjectName(QStringLiteral("clockTopologyCdcFindings"));
    cdcFindings_->setText(tr("Review family paths"));
    cdcFindings_->setToolTip(tr("Open the CDC findings for this clock family"));
    overview->addWidget(cdcFindings_, 0, Qt::AlignVCenter);
    previousFlowPage_->setObjectName(QStringLiteral("previousClockFlowPage"));
    previousFlowPage_->setText(tr("Previous"));
    nextFlowPage_->setObjectName(QStringLiteral("nextClockFlowPage"));
    nextFlowPage_->setText(tr("Next"));
    overview->addWidget(previousFlowPage_, 0, Qt::AlignVCenter);
    overview->addWidget(nextFlowPage_, 0, Qt::AlignVCenter);
    restoreFlowFilters_->setObjectName(QStringLiteral("restoreClockFlowFilters"));
    restoreFlowFilters_->setText(tr("Back to filtered flows"));
    overview->addWidget(restoreFlowFilters_, 0, Qt::AlignVCenter);
    layout->addLayout(overview);
    canvas_->setObjectName(QStringLiteral("clockTopologyCanvas"));
    canvas_->setScene(scene_);
    canvas_->setFocusPolicy(Qt::StrongFocus);
    canvas_->installEventFilter(this);
    canvas_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(canvas_, 1);
    auto* familyOverviewLayout = new QVBoxLayout(familyOverviewPane_);
    familyOverviewLayout->setContentsMargins(0, 0, 0, 0);
    auto* filtersLayout = new QHBoxLayout(overviewFilters_);
    filtersLayout->setContentsMargins(0, 0, 0, 0);
    overviewSearch_->setObjectName(QStringLiteral("clockFamilyOverviewSearch"));
    overviewSearch_->setAccessibleName(tr("Search clocks and clock families"));
    overviewSearch_->setPlaceholderText(tr("Find a clock"));
    overviewSearch_->setClearButtonEnabled(true);
    overviewStatus_->setObjectName(QStringLiteral("clockFamilyOverviewStatus"));
    overviewStatus_->setAccessibleName(tr("Filter clock families by status"));
    overviewStatus_->addItem(tr("All families"), -1);
    overviewStatus_->addItem(tr("Clocks to verify"), kOverviewTimingColumn);
    overviewStatus_->addItem(tr("CDC violations"), kOverviewViolationsColumn);
    overviewStatus_->addItem(tr("CDC review paths"), kOverviewReviewColumn);
    overviewStatus_->addItem(tr("Black-box skips"), kOverviewBlackBoxColumn);
    overviewStatus_->addItem(tr("Unconfirmed drivers"), kOverviewDriverColumn);
    overviewMatchCount_->setObjectName(QStringLiteral("clockFamilyOverviewMatchCount"));
    filtersLayout->addWidget(overviewSearch_, 1);
    filtersLayout->addWidget(overviewStatus_);
    filtersLayout->addWidget(overviewMatchCount_);
    familyOverviewLayout->addWidget(overviewFilters_);
    connect(overviewSearch_, &QLineEdit::textChanged, this, &ClockTopology::applyOverviewFilters);
    connect(overviewStatus_, &QComboBox::currentIndexChanged, this, &ClockTopology::applyOverviewFilters);
    connect(overviewSearch_, &QLineEdit::returnPressed, this, [this] { openOverviewClock(selectedOverviewClock()); });
    familyOverviewTable_->setObjectName(QStringLiteral("clockFamilyOverviewTable"));
    familyOverviewTable_->setAccessibleName(tr("Project clock families"));
    familyOverviewTable_->setHeaderLabels({tr("Clock family"), tr("Clocks"), tr("Clocks to verify"),
                                            tr("CDC violations"), tr("CDC review"), tr("Matching clock"),
                                            tr("Black-box skips"), tr("Driver review")});
    overviewTimingTable_->setObjectName(QStringLiteral("clockFamilyTimingReviewTable"));
    overviewTimingTable_->setAccessibleName(tr("Clocks to verify in the selected family"));
    overviewTimingTable_->setHeaderLabels({tr("Clock"), tr("Timing reason"), tr("Direct source")});
    overviewTimingTable_->setStyleSheet(QStringLiteral("QTreeWidget::item { padding: 4px; }"));
    for (auto* table : {familyOverviewTable_, overviewTimingTable_}) {
        table->setRootIsDecorated(false);
        table->setUniformRowHeights(true);
        table->setAlternatingRowColors(true);
        table->setTextElideMode(Qt::ElideMiddle);
        table->installEventFilter(this);
        makeResizable(table->header());
        table->header()->setStyleSheet(QStringLiteral("QHeaderView::section { padding: 4px 8px; }"));
        familyOverviewLayout->addWidget(table, 1);
        connect(table, &QTreeWidget::currentItemChanged, this, &ClockTopology::updateOverviewActions);
    }
    familyOverviewTable_->header()->moveSection(kOverviewMatchColumn, 1);
    familyOverviewTable_->header()->moveSection(kOverviewDriverColumn,
        familyOverviewTable_->header()->visualIndex(kOverviewTimingColumn) + 1);
    familyOverviewTable_->setColumnWidth(kOverviewMatchColumn, 220);
    familyOverviewTable_->setColumnHidden(kOverviewMatchColumn, true);
    connect(familyOverviewTable_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int column) {
        familyOverviewTable_->setCurrentItem(item);
        if (column == kOverviewTimingColumn)
            openOverviewTiming();
        else if (column == kOverviewViolationsColumn)
            requestOverviewFindings(ClockFlowStatus::Violations);
        else if (column == kOverviewReviewColumn)
            requestOverviewFindings(ClockFlowStatus::Review);
        else if (column == kOverviewBlackBoxColumn)
            requestOverviewBlackBoxSkips();
        else if (column == kOverviewDriverColumn)
            openOverviewDriverReview();
        else
            openOverviewClock(selectedOverviewClock());
    });
    connect(openOverviewFamily_, &QToolButton::clicked, this, [this] { openOverviewClock(selectedOverviewClock()); });
    connect(reviewOverviewTiming_, &QToolButton::clicked, this, &ClockTopology::openOverviewTiming);
    connect(reviewOverviewDrivers_, &QToolButton::clicked, this, &ClockTopology::openOverviewDriverReview);
    connect(backToOverviewFamilies_, &QToolButton::clicked, this, &ClockTopology::backToOverviewFamilies);
    connect(locateOverviewTimingClock_, &QToolButton::clicked, this, [this] {
        openOverviewClock(selectedOverviewTimingClock());
    });
    connect(overviewTimingTable_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        openOverviewClock(clock::ClockId{item->data(0, kClockIdRole).toUInt()});
    });
    connect(reviewOverviewPaths_, &QToolButton::clicked, this, [this] {
        requestOverviewFindings(ClockFlowStatus::All);
    });
    connect(reviewOverviewBlackBox_, &QToolButton::clicked, this, &ClockTopology::requestOverviewBlackBoxSkips);
    connect(overviewViolations_, &QAction::triggered, this, [this] {
        requestOverviewFindings(ClockFlowStatus::Violations);
    });
    connect(overviewReview_, &QAction::triggered, this, [this] {
        requestOverviewFindings(ClockFlowStatus::Review);
    });
    layout->addWidget(familyOverviewPane_, 1);
    auto* treeSelectionLayout = new QHBoxLayout(treeSelection_);
    treeSelectionLayout->setContentsMargins(0, 0, 0, 0);
    treeSelectionName_->setObjectName(QStringLiteral("clockTreeSelectedName"));
    treeSelectionName_->setAccessibleName(tr("Selected clock name"));
    treeSelectionName_->setReadOnly(true);
    treeSelectionName_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    treeSelectionName_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    treeSelectionName_->setFixedHeight(2 * treeSelectionName_->fontMetrics().lineSpacing() + 10);
    treeSelectionLayout->addWidget(treeSelectionName_, 1);
    auto* copyName = new QToolButton(treeSelection_);
    copyName->setObjectName(QStringLiteral("copyClockTreeName"));
    copyName->setText(tr("Copy name"));
    copyName->setAccessibleName(tr("Copy selected clock name"));
    copyName->setFocusPolicy(Qt::TabFocus);
    treeSelectionLayout->addWidget(copyName, 0, Qt::AlignVCenter);
    connect(copyName, &QToolButton::clicked, this, [this] {
        if (!treeSelection_->isHidden())
            QGuiApplication::clipboard()->setText(str(result_->clocks->clock(focusedClock_).name));
    });
    reviewClockSource_->setObjectName(QStringLiteral("reviewClockSource"));
    reviewClockSource_->setText(tr("Review source"));
    reviewClockSource_->setToolTip(tr("Review the black-box module boundary or open the shared clock signal"));
    treeSelectionLayout->addWidget(reviewClockSource_, 0, Qt::AlignVCenter);
    connect(reviewClockSource_, &QToolButton::clicked, this, &ClockTopology::reviewSelectedClockSource);
    reviewClockSkips_->setObjectName(QStringLiteral("reviewSelectedClockBlackBoxSkips"));
    reviewClockSkips_->setToolTip(tr("Show black-box skips captured by or referenced to this clock"));
    treeSelectionLayout->addWidget(reviewClockSkips_, 0, Qt::AlignVCenter);
    connect(reviewClockSkips_, &QToolButton::clicked, this, [this] {
        if (diagram_->currentIndex() == 0)
            requestBlackBoxSkips({focusedClock_, false});
    });
    selectedClockFindings_->setObjectName(QStringLiteral("reviewSelectedClockPaths"));
    treeSelectionLayout->addWidget(selectedClockFindings_, 0, Qt::AlignVCenter);
    connect(selectedClockFindings_, &QToolButton::clicked, this, [this] {
        requestCdcFindings(focusedClock_, false);
    });
    connect(selectedClockViolations_, &QAction::triggered, this, [this] {
        requestCdcFindings(focusedClock_, false, ClockFlowStatus::Violations);
    });
    connect(selectedClockReview_, &QAction::triggered, this, [this] {
        requestCdcFindings(focusedClock_, false, ClockFlowStatus::Review);
    });
    layout->addWidget(treeSelection_);
    flowSelection_->setObjectName(QStringLiteral("clockFlowSelection"));
    flowSelection_->setAccessibleName(tr("Selected CDC direction"));
    flowSelection_->setReadOnly(true);
    flowSelection_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    flowSelection_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    flowSelection_->setFixedHeight(2 * flowSelection_->fontMetrics().lineSpacing() + 10);
    layout->addWidget(flowSelection_);

    const auto resetPage = [this] {
        flowFilterDirty_ = true;
        flowPage_ = 0;
        viewedFlow_.reset();
        isolatedFlow_.reset();
        drawFamily();
    };
    connect(family_, &QComboBox::currentIndexChanged, this, resetPage);
    connect(diagram_, &QComboBox::currentIndexChanged, this, [this, resetPage] {
        updateFamilyChoices(selectedFamily());
        resetPage();
    });
    connect(treeFilter_, &QComboBox::currentIndexChanged, this, [this] {
        const auto selected = focusedClock_;
        const auto filter = treeFilter();
        updateFamilyChoices(selectedFamily());
        drawFamily();
        if (selected.valid() && treeIncludes(selected, filter))
            focusClock(selected);
    });
    const auto locateMatch = [this] { locateClock(clockSearchMatch()); };
    connect(clockSearch_, &QLineEdit::textChanged, this, [this] {
        locateClock_->setEnabled(clockSearchMatch().valid());
    });
    connect(clockSearch_, &QLineEdit::returnPressed, this, locateMatch);
    connect(locateClock_, &QToolButton::clicked, this, locateMatch);
    connect(contextView_, &QToolButton::clicked, this, [this] {
        if (showingClockContext())
            leaveClockContext();
        else
            showClockContext();
    });
    connect(completions, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this](const QModelIndex& choice) {
        bool valid = false;
        const auto id = choice.data(kClockIdRole).toUInt(&valid);
        if (valid)
            locateClock(clock::ClockId{id});
    });
    connect(flowScope_, &QComboBox::currentIndexChanged, this, resetPage);
    connect(flowStatus_, &QComboBox::currentIndexChanged, this, resetPage);
    connect(filterByEndpoint_, &QToolButton::toggled, this, resetPage);
    connect(flowSearch_, &QLineEdit::textChanged, this, resetPage);
    connect(launchSearch_, &QLineEdit::textChanged, this, resetPage);
    connect(captureSearch_, &QLineEdit::textChanged, this, resetPage);
    connect(restoreFlowFilters_, &QToolButton::clicked, this, [this] {
        leaveIsolatedFlow();
        drawFamily(viewedFlow_);
    });
    connect(previousFlowPage_, &QToolButton::clicked, this, [this] {
        if (flowPage_ != 0) {
            --flowPage_;
            viewedFlow_.reset();
        }
        drawFamily();
    });
    connect(nextFlowPage_, &QToolButton::clicked, this, [this] {
        if ((flowPage_ + 1) * kFlowsPerPage < matchedFlows_.size()) {
            ++flowPage_;
            viewedFlow_.reset();
        }
        drawFamily();
    });
    connect(fit, &QToolButton::clicked, canvas_, &SchematicCanvas::fit);
    connect(review_, &QToolButton::clicked, this, &ClockTopology::focusNextReview);
    connect(cdcFindings_, &QToolButton::clicked, this, [this] {
        requestDisplayedTreeFindings(ClockFlowStatus::All);
    });
    connect(legend_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == QLatin1StringView(kUnknownPeriodsLink))
            treeFilter_->setCurrentIndex(treeFilter_->findData(static_cast<int>(TreeFilter::UnknownPeriods)));
        else if (link == QLatin1StringView(kViolationsLink))
            requestDisplayedTreeFindings(ClockFlowStatus::Violations);
        else if (link == QLatin1StringView(kReviewLink))
            requestDisplayedTreeFindings(ClockFlowStatus::Review);
    });
    connect(canvas_, &SchematicCanvas::nodeDoubleClicked, this, [this](std::size_t index) {
        if (diagram_->currentIndex() == 1)
            requestFlow(index);
    });
    connect(canvas_, &SchematicCanvas::nodeClicked, this, [this](std::size_t index) {
        if (flowDisplayed_)
            selectDisplayedFlow(index);
        else if (diagram_->currentIndex() == 0 && index < branches_.size())
            activateVisibleTreeClock(clock::ClockId{static_cast<std::uint32_t>(index)});
    });
    connect(canvas_, &QWidget::customContextMenuRequested, this, &ClockTopology::openClockMenu);
    connect(export_, &QToolButton::clicked, this, [this] {
        if (showingClockContext())
            chooseSvgDestination(SvgScope::ClockContext);
        else if (showingFilteredOverview())
            chooseSvgDestination(SvgScope::FilteredFamilyOverview);
        else if (diagram_->currentIndex() == kFamilyOverview)
            chooseSvgDestination(overviewTimingRoot_.valid() ? SvgScope::FamilyTimingReview : SvgScope::FamilyOverview);
        else
            chooseSvgDestination(SvgScope::Diagram);
    });
    setResult(nullptr);
}

void ClockTopology::openClockMenu(const QPoint& position) {
    const auto node = canvas_->nodeIdAt(position);
    if (!node)
        return;
    const auto global = canvas_->viewport()->mapToGlobal(position);
    if (diagram_->currentIndex() == 1) {
        openFlowMenu(*node, global);
        return;
    }
    const auto index = static_cast<int>(*node);
    const auto id = clock::ClockId{static_cast<std::uint32_t>(*node)};
    const auto& branch = branches_[*node];
    const auto parent = branch.parent;
    const auto status = displayedTreeStatus();
    const auto findings = branch.clockFindings.matching(status);
    const auto snapshot = result_;
    const auto* view = canvas_->scene();
    QMenu menu(this);
    auto* cdc = findings.total() ? menu.addAction(tr("Review CDC paths (%1)").arg(findings.total())) : nullptr;
    auto* violations = findings.violations
        ? menu.addAction(tr("Review CDC violations (%1)").arg(findings.violations)) : nullptr;
    auto* review = findings.review ? menu.addAction(tr("Open CDC review paths (%1)").arg(findings.review)) : nullptr;
    auto* master = parent.valid() ? menu.addAction(tr("Review relation from master")) : nullptr;
    auto* launch = menu.addAction(tr("Use as launch clock"));
    auto* capture = menu.addAction(tr("Use as capture clock"));
    const auto* choice = menu.exec(global);
    if (!choice || result_ != snapshot || diagram_->currentIndex() != 0 || canvas_->scene() != view ||
        displayedTreeStatus() != status ||
        canvas_->nodeIdAt(position) != node)
        return;
    if (choice == cdc)
        requestCdcFindings(id, false);
    else if (choice == violations)
        requestCdcFindings(id, false, ClockFlowStatus::Violations);
    else if (choice == review)
        requestCdcFindings(id, false, ClockFlowStatus::Review);
    else if (choice == master)
        emit relationRequested(static_cast<int>(parent.index()), index);
    else if (choice == launch)
        emit relationRequested(index, -1);
    else if (choice == capture)
        emit relationRequested(-1, index);
}

void ClockTopology::setActiveProject(engine::ReportProjectPaths paths) {
    activeProject_ = std::move(paths);
}

void ClockTopology::setExportAllowed(bool allowed) {
    exportAllowed_ = allowed;
    updateExportButton();
}

void ClockTopology::setClockNames(const clock::ClockModel* model) {
    clockSearch_->completer()->popup()->hide();
    clockNames_ = clockReviewNames(model);
    clockLabels_ = clockCardLabels(clockNames_);
    clockChoices_->clear();
    for (std::size_t i = 0; i < clockNames_.size(); ++i) {
        auto* choice = new QStandardItem(clockNames_[i]);
        choice->setData(static_cast<unsigned int>(i), kClockIdRole);
        clockChoices_->appendRow(choice);
    }
    clockChoices_->sort(0);
    if (!model)
        clockSearch_->clear();
    locateClock_->setEnabled(clockSearchMatch().valid());
}

clock::ClockId ClockTopology::clockSearchMatch() const {
    const auto query = clockSearch_->text().trimmed();
    if (query.isEmpty())
        return {};
    clock::ClockId exact;
    clock::ClockId partial;
    bool multiplePartial = false;
    for (std::size_t i = 0; i < clockNames_.size(); ++i) {
        const auto& name = clockNames_[i];
        const clock::ClockId id{static_cast<std::uint32_t>(i)};
        if (name.compare(query, Qt::CaseInsensitive) == 0) {
            if (exact.valid())
                return {};
            exact = id;
        } else if (name.contains(query, Qt::CaseInsensitive)) {
            multiplePartial = partial.valid();
            partial = id;
        }
    }
    if (exact.valid())
        return exact;
    return multiplePartial ? clock::ClockId{} : partial;
}

void ClockTopology::locateClock(clock::ClockId clock) {
    if (!clock.valid() || clock.index() >= branches_.size())
        return;
    focusClock(clock);
    emit clockActivated(clock.index());
}

ClockTopology::TreeFilter ClockTopology::treeFilter() const {
    return static_cast<TreeFilter>(treeFilter_->currentData().toInt());
}

bool ClockTopology::hasTreeFilters() const {
    return result_ && (result_->cdc || std::ranges::any_of(roots_, [this](auto root) {
        return branches_[root.index()].subtreeUnknownPeriods != 0;
    }));
}

bool ClockTopology::showsFamilyCdcFindings(TreeFilter filter) {
    return filter != TreeFilter::BlackBoxSkips && filter != TreeFilter::UnknownPeriods;
}

ClockFlowStatus ClockTopology::treeCdcStatus(TreeFilter filter) {
    if (filter == TreeFilter::Violations)
        return ClockFlowStatus::Violations;
    if (filter == TreeFilter::Review)
        return ClockFlowStatus::Review;
    return ClockFlowStatus::All;
}

bool ClockTopology::treeIncludes(clock::ClockId id, TreeFilter filter) const {
    const auto& branch = branches_[id.index()];
    if (filter == TreeFilter::UnknownPeriods)
        return branch.subtreeUnknownPeriods != 0;
    if (filter == TreeFilter::BlackBoxSkips)
        return branch.subtreeHasBlackBoxSkips;
    return filter == TreeFilter::AllClocks || branch.subtreeHasFindings(treeCdcStatus(filter));
}

ClockFlowStatus ClockTopology::displayedTreeStatus() const {
    return showingClockContext() || diagram_->currentIndex() == kFamilyOverview
        ? ClockFlowStatus::All : treeCdcStatus(treeFilter());
}

clock::ClockId ClockTopology::selectedFamily() const {
    bool valid = false;
    const auto id = family_->currentData().toUInt(&valid);
    return valid ? clock::ClockId{id} : clock::ClockId{};
}

void ClockTopology::updateFamilyChoices(clock::ClockId selected) {
    const auto filter = diagram_->currentIndex() == 0 ? treeFilter() : TreeFilter::AllClocks;
    const auto status = treeCdcStatus(filter);
    auto choices = roots_;
    if (filter == TreeFilter::UnknownPeriods) {
        std::ranges::stable_sort(choices, std::greater{}, [this](auto id) {
            return branches_[id.index()].subtreeUnknownPeriods;
        });
    } else if (filter == TreeFilter::BlackBoxSkips) {
        std::ranges::stable_sort(choices, std::greater{}, [this](auto id) {
            return branches_[id.index()].familyBlackBoxSkips.count();
        });
    } else if (filter != TreeFilter::AllClocks) {
        std::ranges::stable_sort(choices, std::greater{}, [&](auto id) {
            const auto findings = branches_[id.index()].familyFindings.matching(status);
            return std::pair{findings.violations, findings.review};
        });
    }
    const QSignalBlocker block(family_);
    family_->clear();
    for (const auto id : choices) {
        const auto& name = clockNames_[id.index()];
        const auto& branch = branches_[id.index()];
        const auto& findings = branch.familyFindings;
        const auto label = filter == TreeFilter::UnknownPeriods ? tr("Unknown periods %1 · %2").arg(branch.subtreeUnknownPeriods).arg(name)
            : filter == TreeFilter::BlackBoxSkips ? tr("Black-box skips %1 · %2")
                                                                  .arg(branch.familyBlackBoxSkips.count()).arg(name)
            : filter != TreeFilter::AllClocks ? tr("%1 · %2").arg(findings.text(status), name)
            : findings.total() ? tr("%1 (%2 clocks · %3)").arg(name).arg(branch.subtreeSize).arg(findings.text())
                               : tr("%1 (%2 clocks)").arg(name).arg(branch.subtreeSize);
        family_->addItem(label, id.value);
        family_->setItemData(family_->count() - 1, name, Qt::ToolTipRole);
    }
    if (const int index = family_->findData(selected.value); index >= 0)
        family_->setCurrentIndex(index);
}

void ClockTopology::focusClock(clock::ClockId clock) {
    if (!clock.valid() || clock.index() >= branches_.size())
        return;
    const bool keepContext = showingClockContext();
    diagram_->setCurrentIndex(0);
    const auto root = branches_[clock.index()].root;
    const int family = family_->findData(root.value);
    if (family < 0)
        return;
    family_->setCurrentIndex(family);
    if (!keepContext && !treeIncludes(clock, treeFilter())) {
        const QSignalBlocker block(treeFilter_);
        treeFilter_->setCurrentIndex(0);
        updateFamilyChoices(root);
        drawFamily();
    }

    const auto* target = selectTreeClock(clock);
    if (keepContext) {
        showClockContext();
        return;
    }
    if (!target) {
        focusedClock_ = {};
        updateTreeSelection();
        return;
    }
    layout()->activate();
    const auto scale = canvas_->transform().m11();
    if (scale > 0)
        canvas_->zoomBy(std::max(0.9, scale) / scale);
    canvas_->centerOn(target->bounds.center());
    contextView_->setEnabled(true);
    updateExportButton();
}

const ClockTopology::Card* ClockTopology::selectTreeClock(clock::ClockId clock) {
    const auto target = std::ranges::find(cards_, clock, &Card::id);
    const auto setWidth = [](QGraphicsPathItem* card, double width) {
        auto pen = card->pen();
        pen.setWidthF(width);
        card->setPen(pen);
    };
    if (focusedCard_)
        setWidth(focusedCard_, kCardOutline);
    focusedClock_ = clock;
    focusedCard_ = target == cards_.end() ? nullptr : target->item;
    if (focusedCard_)
        setWidth(focusedCard_, kFocusedOutline);
    if (familySourceChain_)
        familySourceChain_->setPath(tracePath(sourceChain(cards_, clock)));
    updateTreeSelection();
    return target == cards_.end() ? nullptr : &*target;
}

void ClockTopology::activateVisibleTreeClock(clock::ClockId clock) {
    if (!clock.valid())
        return;
    if (clock == focusedClock_) {
        emit clockActivated(clock.index());
        return;
    }
    if (showingClockContext()) {
        locateClock(clock);
    } else if (const auto* card = selectTreeClock(clock)) {
        contextView_->setEnabled(true);
        updateExportButton();
        layout()->activate();
        canvas_->ensureVisible(card->bounds, 12, 12);
        emit clockActivated(clock.index());
    }
}

void ClockTopology::updateFindingMenu(QToolButton& button, QMenu& menu, QAction& violations, QAction& review,
                                      const Findings& findings) {
    const auto total = findings.total();
    const bool mixed = findings.violations && findings.review;
    // Close an open menu before the selection or analysis can replace its counts and destination.
    if (menu.isVisible())
        menu.close();
    auto* activeMenu = mixed ? &menu : nullptr;
    button.setPopupMode(mixed ? QToolButton::MenuButtonPopup : QToolButton::DelayedPopup);
    if (button.menu() != activeMenu)
        button.setMenu(activeMenu);
    button.setText(total ? tr("Review paths (%1)").arg(total) : tr("Review paths"));
    button.setEnabled(total > 0);
    violations.setEnabled(mixed);
    review.setEnabled(mixed);
    if (mixed) {
        violations.setText(tr("Review CDC violations (%1)").arg(findings.violations));
        review.setText(tr("Open CDC review paths (%1)").arg(findings.review));
    }
}

void ClockTopology::updateTreeSelection() {
    const bool selected = diagram_->currentIndex() == 0 && focusedClock_.valid() &&
                          focusedClock_.index() < branches_.size();
    const auto status = displayedTreeStatus();
    const auto findings = selected ? branches_[focusedClock_.index()].clockFindings.matching(status) : Findings{};
    const bool hasFindings = findings.total() > 0;
    updateFindingMenu(*selectedClockFindings_, *selectedClockFindingsMenu_, *selectedClockViolations_,
                      *selectedClockReview_, findings);
    selectedClockFindings_->setVisible(hasFindings);
    if (hasFindings) {
        selectedClockFindings_->setAccessibleName(tr("Review selected clock paths (%1)").arg(findings.total()));
        selectedClockFindings_->setToolTip(tr("Open CDC findings for the selected clock · %1").arg(findings.text(status)));
    }
    if (!selected) {
        treeSelection_->hide();
        treeSelectionName_->clear();
        return;
    }
    const auto& clock = result_->clocks->clock(focusedClock_);
    reviewClockSource_->setVisible(std::ranges::any_of(clock.blackBoxSources, [this](const auto& source) {
        return canReviewBlackBoxSource(source);
    }) || std::ranges::any_of(clock.ambiguousBlackBoxSources, [](const auto& source) {
        return !source.location.file.empty();
    }));
    const auto skips = branches_[focusedClock_.index()].clockBlackBoxSkips.count();
    reviewClockSkips_->setVisible(skips != 0);
    reviewClockSkips_->setText(tr("Review skips (%1)").arg(skips));
    const auto name = str(clock.name);
    if (treeSelectionName_->toPlainText() != name)
        treeSelectionName_->setPlainText(name);
    treeSelection_->show();
}

bool ClockTopology::canReviewBlackBoxSource(const clock::BlackBoxClockSource& source) const {
    return !source.location.file.empty() || (result_->cdc && !result_->cdc->uncheckedModuleConnections.empty());
}

void ClockTopology::reviewSelectedClockSource() {
    if (treeSelection_->isHidden() || reviewClockSource_->isHidden())
        return;
    const auto snapshot = result_;
    const auto selected = focusedClock_;
    const auto& clock = snapshot->clocks->clock(selected);
    const auto stillSelected = [this, snapshot, selected] {
        return result_ == snapshot && focusedClock_ == selected && diagram_->currentIndex() == 0;
    };
    QMenu menu(this);
    const auto menuLabel = [](QString label) { return label.replace(u'&', QStringLiteral("&&")); };
    std::set<std::pair<std::string_view, std::string_view>> instances;
    for (const auto& source : clock.blackBoxSources) {
        if (!canReviewBlackBoxSource(source) || !instances.emplace(source.instance, source.module).second)
            continue;
        auto* action = menu.addAction(menuLabel(tr("Review %1 (%2)").arg(str(source.instance), str(source.module))));
        connect(action, &QAction::triggered, this, [this, stillSelected, source] {
            if (stillSelected())
                emit blackBoxSourceRequested(source);
        });
    }
    for (const auto& source : clock.ambiguousBlackBoxSources) {
        if (source.location.file.empty())
            continue;
        auto* action = menu.addAction(menuLabel(tr("Open shared signal %1").arg(str(source.signalName))));
        connect(action, &QAction::triggered, this, [this, stillSelected, location = source.location] {
            if (stillSelected())
                emit clockSourceLocationRequested(str(location.file), static_cast<int>(location.line));
        });
    }
    const auto choices = menu.actions();
    if (choices.size() == 1)
        choices.front()->trigger();
    else if (!choices.isEmpty())
        menu.exec(reviewClockSource_->mapToGlobal(reviewClockSource_->rect().bottomLeft()));
}

void ClockTopology::focusNextReview() {
    if (reviewClocks_.empty())
        return;
    const auto selected = std::ranges::find(reviewClocks_, focusedClock_);
    auto next = std::ranges::next(selected, 1, reviewClocks_.end());
    if (selected == reviewClocks_.end()) {
        const auto root = selectedFamily();
        next = std::ranges::find_if(reviewClocks_, [&](auto id) { return branches_[id.index()].root == root; });
    }
    const auto id = next != reviewClocks_.end() ? *next : reviewClocks_.front();
    locateClock(id);
}

std::array<clock::ClockId, 2> ClockTopology::pathScopes(const ClockFlowKey& key, bool family) const {
    const auto scope = [&](clock::ClockId clock) {
        return family && clock.valid() ? branches_[clock.index()].root : clock;
    };
    const auto launch = scope(key.launch);
    const auto capture = scope(key.capture);
    return {launch, capture == launch ? clock::ClockId{} : capture};
}

void ClockTopology::indexCdcFindings() {
    if (!result_->cdc)
        return;
    const auto visitScopes = [this](const auto& visit) {
        const auto& paths = result_->cdc->paths;
        const auto* clocks = result_->clocks.get();
        for (std::size_t row = 0; row < paths.size(); ++row) {
            const auto& path = paths[row];
            const auto status = clockFlowFindingStatus(path);
            if (!status)
                continue;
            const auto key = clockFlowKey(path, clocks);
            for (const auto id : pathScopes(key, false))
                if (id.valid())
                    visit(id, false, *status, row, path.id);
            for (const auto id : pathScopes(key, true))
                if (id.valid())
                    visit(id, true, *status, row, path.id);
        }
    };
    std::size_t membershipCount = 0;
    visitScopes([&](clock::ClockId id, bool family, ClockFlowStatus status, std::size_t row, std::size_t pathId) {
        auto& branch = branches_[id.index()];
        auto& findings = family ? branch.familyFindings : branch.clockFindings;
        auto& count = status == ClockFlowStatus::Violations ? findings.violations : findings.review;
        ++count;
        ++membershipCount;
        treeFindingRowsAreIds_ &= row == pathId;
    });
    if (membershipCount == 0)
        return;

    // Keep each scope's two verdict ranges adjacent and ordered by analysis row.
    struct VerdictCursors { std::size_t violations; std::size_t review; };
    struct ScopeCursors { VerdictCursors clock; VerdictCursors family; };
    std::vector<ScopeCursors> cursors(branches_.size());
    std::size_t begin = 0;
    const auto assignRange = [&](const Findings& findings, std::size_t& offset, VerdictCursors& cursor) {
        offset = begin;
        cursor = {begin, begin + findings.violations};
        begin += findings.total();
    };
    for (std::size_t i = 0; i < branches_.size(); ++i) {
        auto& branch = branches_[i];
        assignRange(branch.clockFindings, branch.clockFindingOffset, cursors[i].clock);
        assignRange(branch.familyFindings, branch.familyFindingOffset, cursors[i].family);
    }
    treeFindingRows_.resize(membershipCount);
    visitScopes([&](clock::ClockId id, bool family, ClockFlowStatus status, std::size_t row, std::size_t) {
        auto& cursor = family ? cursors[id.index()].family : cursors[id.index()].clock;
        auto& offset = status == ClockFlowStatus::Violations ? cursor.violations : cursor.review;
        treeFindingRows_[offset++] = row;
    });
}

void ClockTopology::indexBlackBoxSkips() {
    if (!result_->cdc)
        return;
    const auto& cdc = *result_->cdc;
    const auto& clocks = *result_->clocks;
    const auto blackBox = [&cdc](const auto& row) {
        return cdc.nodes.at(row.source).kind == cdc::SourceKind::BlackBox;
    };
    std::vector<clock::ClockId> captures;
    std::vector<clock::ClockId> roots;
    for (std::size_t i = 0; i < cdc.skippedFromUnclockedSources.size(); ++i) {
        const auto& row = cdc.skippedFromUnclockedSources[i];
        if (!blackBox(row))
            continue;
        const auto* capture = cdc::skippedRegisterCapture(&clocks, cdc::SourceKind::BlackBox,
                                                           cdc.nodes.at(row.destination), row);
        if (!capture)
            continue;
        captures.clear();
        roots.clear();
        for (const auto& edge : capture->clocks) {
            if (!edge.clock.valid() || edge.clock.index() >= branches_.size() ||
                std::ranges::find(captures, edge.clock) != captures.end())
                continue;
            captures.push_back(edge.clock);
            auto& branch = branches_[edge.clock.index()];
            branch.clockBlackBoxSkips.storage.push_back(i);
            const auto root = branch.root;
            if (std::ranges::find(roots, root) == roots.end()) {
                roots.push_back(root);
                branches_[root.index()].familyBlackBoxSkips.storage.push_back(i);
            }
        }
    }
    if (!std::ranges::any_of(cdc.skippedToTimedOutputs, blackBox))
        return;
    std::unordered_map<std::string_view, clock::ClockId> clocksByName;
    for (std::size_t i = 0; i < clocks.clocks.size(); ++i) {
        const auto [entry, unique] = clocksByName.emplace(clocks.clocks[i].name, clock::ClockId{static_cast<std::uint32_t>(i)});
        if (!unique)
            entry->second = clock::ClockId{};
    }
    for (std::size_t i = 0; i < cdc.skippedToTimedOutputs.size(); ++i) {
        const auto& row = cdc.skippedToTimedOutputs[i];
        if (!blackBox(row))
            continue;
        if (const auto found = clocksByName.find(row.clock); found != clocksByName.end() && found->second.valid()) {
            auto& branch = branches_[found->second.index()];
            branch.clockBlackBoxSkips.outputs.push_back(i);
            branches_[branch.root.index()].familyBlackBoxSkips.outputs.push_back(i);
        }
    }
}

void ClockTopology::requestDisplayedTreeFindings(ClockFlowStatus status) {
    if (diagram_->currentIndex() != 0)
        return;
    if (showingClockContext()) {
        requestCdcFindings(focusedClock_, false, status);
    } else {
        requestCdcFindings(selectedFamily(), true, status);
    }
}

void ClockTopology::requestCdcFindings(clock::ClockId id, bool family, ClockFlowStatus status) {
    if (!result_ || !result_->cdc || !id.valid() || id.index() >= branches_.size())
        return;
    const auto displayed = displayedTreeStatus();
    if (status == ClockFlowStatus::All)
        status = displayed;
    else if (displayed != ClockFlowStatus::All && displayed != status)
        return;
    const auto& branch = branches_[id.index()];
    const auto& findings = family ? branch.familyFindings : branch.clockFindings;
    const auto count = findings.matching(status).total();
    if (!count)
        return;
    const auto rows = std::span<const std::size_t>(treeFindingRows_).subspan(
        family ? branch.familyFindingOffset : branch.clockFindingOffset, findings.total());
    const auto violations = rows.first(findings.violations);
    const auto review = rows.last(findings.review);
    std::vector<std::size_t> paths;
    if (status == ClockFlowStatus::All && !violations.empty() && !review.empty()) {
        paths.reserve(count);
        std::ranges::merge(violations, review, std::back_inserter(paths));
    } else {
        const auto matching = status == ClockFlowStatus::Violations ? violations
            : status == ClockFlowStatus::Review ? review : rows;
        paths.assign(matching.begin(), matching.end());
    }
    if (!treeFindingRowsAreIds_)
        std::ranges::transform(paths, paths.begin(), [this](std::size_t row) { return result_->cdc->paths[row].id; });
    const ClockTreeScope scope{id, family, status};
    emit cdcFindingsRequested(clockTreeLabel(scope, clockNames_), paths, scope);
}

void ClockTopology::collectFlows() {
    if (flowsCollected_)
        return;
    flowsCollected_ = true;

    std::map<ClockFlowKey, Flow> grouping;
    const auto& paths = result_->cdc->paths;
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const auto& path = paths[index];
        const auto status = clockFlowFindingStatus(path);
        if (!status)
            continue;
        auto& flow = grouping[clockFlowKey(path, result_->clocks.get())];
        flow.pathIndices.push_back(index);
        if (*status == ClockFlowStatus::Violations)
            ++flow.findings.violations;
        else
            ++flow.findings.review;
    }
    flows_.reserve(grouping.size());
    for (auto& [key, flow] : grouping) {
        flow.key = key;
        flows_.push_back(std::move(flow));
    }
    std::ranges::stable_sort(flows_, [](const Flow& a, const Flow& b) {
        return std::tie(a.findings.violations, a.findings.review) > std::tie(b.findings.violations, b.findings.review);
    });
}

ClockFlowStatus ClockTopology::flowStatus() const {
    if (isolatedFlow_)
        return isolatedFlow_->scope.status;
    return static_cast<ClockFlowStatus>(flowStatus_->currentData().toInt());
}

clock::ClockId ClockTopology::selectedFlowRoot() const {
    return flowScope_->currentIndex() == 0 ? selectedFamily() : clock::ClockId{};
}

ClockTopology::FlowQuery ClockTopology::flowQuery() const {
    if (filterByEndpoint_->isChecked())
        return {{}, launchSearch_->text().trimmed(), captureSearch_->text().trimmed()};
    return {flowSearch_->text().trimmed(), {}, {}};
}

bool ClockTopology::matchesFlow(const Flow& flow, clock::ClockId root, ClockFlowStatus status,
                                const FlowQuery& query) const {
    const auto inFamily = [&](clock::ClockId id) {
        return id.valid() && branches_[id.index()].root == root;
    };
    const auto matches = [&](bool launch, const QString& term) {
        return term.isEmpty() || clockFlowEndpointName(flow.key, launch, clockNames_).contains(term, Qt::CaseInsensitive);
    };
    return (!root.valid() || inFamily(flow.key.launch) || inFamily(flow.key.capture)) &&
           flow.findings.matching(status).total() != 0 &&
           (matches(true, query.either) || matches(false, query.either)) &&
           matches(true, query.launch) && matches(false, query.capture);
}

std::optional<std::size_t> ClockTopology::flowIndex(const ClockFlowKey& key) const {
    const auto found = std::ranges::find(flows_, key, &Flow::key);
    return found == flows_.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - flows_.begin())};
}

bool ClockTopology::comparingFlows() const {
    return isolatedFlow_ && isolatedFlow_->compareReverse;
}

void ClockTopology::isolateFlow(const ClockFlowScope& scope, bool compareReverse) {
    if (isolatedFlow_) {
        isolatedFlow_->scope = scope;
        isolatedFlow_->compareReverse = compareReverse;
    } else {
        isolatedFlow_ = IsolatedFlow{scope, flowPage_, viewedFlow_, compareReverse};
    }
    flowPage_ = 0;
}

void ClockTopology::showFlow(const ClockFlowKey& key) {
    if (diagram_->currentIndex() != 1) {
        const QSignalBlocker block(diagram_);
        diagram_->setCurrentIndex(1);
        updateFamilyChoices(selectedFamily());
    }
    viewedFlow_ = key;
    flowFilterDirty_ = true;
    drawFamily(key);
}

void ClockTopology::leaveIsolatedFlow() {
    if (!isolatedFlow_)
        return;
    flowPage_ = isolatedFlow_->previousPage;
    viewedFlow_ = isolatedFlow_->previousSelection;
    isolatedFlow_.reset();
    flowFilterDirty_ = true;
}

void ClockTopology::focusFlow(const ClockFlowScope& scope) {
    if (!result_ || !result_->cdc)
        return;
    collectFlows();
    const auto index = flowIndex(scope.key);
    if (!index)
        return;
    const auto& flow = flows_[*index];
    const auto requested = flow.findings.matching(scope.status);
    if (requested.total() == 0)
        return;
    if (comparingFlows() &&
        (scope.key == isolatedFlow_->scope.key || scope.key == reverseFlowKey(isolatedFlow_->scope.key)) &&
        flow.findings.matching(flowStatus()) == requested) {
        showFlow(scope.key);
        return;
    }
    const auto status = static_cast<ClockFlowStatus>(flowStatus_->currentData().toInt());
    const bool included = flow.findings.matching(status) == requested &&
                          matchesFlow(flow, selectedFlowRoot(), status, flowQuery());
    if (included)
        leaveIsolatedFlow();
    else
        isolateFlow(scope);
    showFlow(scope.key);
}

void ClockTopology::matchFlows(clock::ClockId root) {
    flowFilterDirty_ = false;
    matchedFlows_.clear();
    matchedFindings_ = {};
    if (isolatedFlow_) {
        const auto add = [&](const ClockFlowKey& key) {
            if (const auto index = flowIndex(key)) {
                matchedFlows_.push_back(*index);
                const auto counts = flows_[*index].findings.matching(isolatedFlow_->scope.status);
                matchedFindings_.violations += counts.violations;
                matchedFindings_.review += counts.review;
            }
        };
        add(isolatedFlow_->scope.key);
        if (comparingFlows())
            add(reverseFlowKey(isolatedFlow_->scope.key));
        return;
    }
    const auto status = flowStatus();
    const auto query = flowQuery();
    for (std::size_t i = 0; i < flows_.size(); ++i) {
        const auto& flow = flows_[i];
        if (!matchesFlow(flow, root, status, query))
            continue;
        const auto counts = flow.findings.matching(status);
        matchedFlows_.push_back(i);
        matchedFindings_.violations += counts.violations;
        matchedFindings_.review += counts.review;
    }
    if (status == ClockFlowStatus::Review)
        std::ranges::stable_sort(matchedFlows_, std::greater{}, [&](auto i) { return flows_[i].findings.review; });
}

const ClockTopology::Flow* ClockTopology::displayedFlow(std::size_t index) const {
    if (!flowDisplayed_)
        return nullptr;
    const auto page = pageFlows();
    return std::ranges::find(page, index) == page.end() ? nullptr : &flows_[index];
}

void ClockTopology::selectDisplayedFlow(std::size_t index) {
    const auto* flow = displayedFlow(index);
    if (!flow)
        return;
    const auto row = flowRow(flow->key);
    if (viewedFlow_ != flow->key) {
        viewedFlow_ = flow->key;
        for (auto* item : scene_->items()) {
            auto* shape = qgraphicsitem_cast<QGraphicsRectItem*>(item);
            const auto id = item->data(SchematicCanvas::kNodeIdRole);
            if (shape && id.isValid())
                paintFlowSelection(*shape, id.toULongLong() == index);
        }
        showFlowSelection(flow);
        updateExportButton();
        layout()->activate();
    }
    if (row) {
        const auto bounds = highlightedFlowBounds(*row);
        canvas_->revealVertically(bounds.top(), bounds.height());
    }
}

bool ClockTopology::eventFilter(QObject* watched, QEvent* event) {
    if (watched == coverageNotice_ && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        updateCoverageNoticeHeight();
    if (event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);
    const auto* key = static_cast<QKeyEvent*>(event);
    if ((key->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier)
        return QWidget::eventFilter(watched, event);
    if ((watched == familyOverviewTable_ || watched == overviewTimingTable_) &&
        (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
        if (!key->isAutoRepeat()) {
            if (watched == familyOverviewTable_ && familyOverviewTable_->currentColumn() == kOverviewDriverColumn)
                openOverviewDriverReview();
            else
                openOverviewClock(watched == familyOverviewTable_ ? selectedOverviewClock() : selectedOverviewTimingClock());
        }
        return true;
    }
    if (watched != canvas_)
        return QWidget::eventFilter(watched, event);
    if (!flowDisplayed_) {
        if (diagram_->currentIndex() == 0 && handleTreeKey(*key))
            return true;
        return QWidget::eventFilter(watched, event);
    }

    const auto row = viewedFlow_ ? flowRow(*viewedFlow_) : std::nullopt;
    const auto first = flowPage_ * kFlowsPerPage;
    const auto last = matchedFlows_.size() - 1;
    const auto selected = row ? std::optional{first + *row} : std::nullopt;
    switch (key->key()) {
        case Qt::Key_Up:
            if (selected)
                selectFlowPosition(*selected == 0 ? 0 : *selected - 1);
            else
                selectFlowPosition(first + pageFlows().size() - 1);
            return true;
        case Qt::Key_Down:
            selectFlowPosition(selected ? std::min(*selected + 1, last) : first);
            return true;
        case Qt::Key_Home:
            selectFlowPosition(0);
            return true;
        case Qt::Key_End:
            selectFlowPosition(last);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (!selected)
                return QWidget::eventFilter(watched, event);
            if (!key->isAutoRepeat())
                requestFlow(matchedFlows_[*selected]);
            return true;
        default:
            return QWidget::eventFilter(watched, event);
    }
}

bool ClockTopology::handleTreeKey(const QKeyEvent& event) {
    const bool context = showingClockContext();
    if (!context && cards_.empty())
        return false;
    const auto key = event.key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (!focusedClock_.valid())
            return false;
        if (!event.isAutoRepeat()) {
            if (!context && treeFilter() == TreeFilter::BlackBoxSkips)
                requestBlackBoxSkips({focusedClock_, false});
            else
                requestCdcFindings(focusedClock_, false);
        }
        return true;
    }
    const bool vertical = key == Qt::Key_Up || key == Qt::Key_Down;
    if (key != Qt::Key_Left && key != Qt::Key_Right && (!vertical || context))
        return false;

    clock::ClockId target;
    if (!focusedClock_.valid()) {
        target = cards_.front().id;
    } else if (key == Qt::Key_Left) {
        target = branches_[focusedClock_.index()].parent;
    } else if (key == Qt::Key_Right) {
        const auto& children = branches_[focusedClock_.index()].children;
        const auto filter = context ? TreeFilter::AllClocks : treeFilter();
        const auto first = std::ranges::find_if(children, [&](auto child) { return treeIncludes(child, filter); });
        if (first != children.end())
            target = *first;
    } else if (focusedCard_) {
        const auto center = focusedCard_->sceneBoundingRect().center();
        const auto step = key == Qt::Key_Up ? -1.0 : 1.0;
        auto closest = std::numeric_limits<double>::max();
        for (const auto& card : cards_) {
            const auto position = card.bounds.center();
            const auto distance = (position.y() - center.y()) * step;
            if (qFuzzyCompare(position.x(), center.x()) && distance > 0 && distance < closest) {
                closest = distance;
                target = card.id;
            }
        }
    }

    activateVisibleTreeClock(target);
    return true;
}

void ClockTopology::selectFlowPosition(std::size_t position) {
    const auto index = matchedFlows_[position];
    if (position / kFlowsPerPage != flowPage_) {
        auto view = canvas_->savedView();
        const auto direction = flows_[index].key;
        viewedFlow_ = direction;
        drawFamily(direction);
        if (view) {
            const auto bounds = highlightedFlowBounds(position % kFlowsPerPage);
            view->center.setY(bounds.center().y());
            canvas_->restoreView(*view);
            canvas_->revealVertically(bounds.top(), bounds.height());
        }
    } else {
        selectDisplayedFlow(index);
    }
}

void ClockTopology::showFlowSelection(const Flow* flow) {
    if (!flow) {
        flowSelection_->hide();
        return;
    }
    const auto launch = clockFlowEndpointName(flow->key, true, clockNames_);
    const auto capture = clockFlowEndpointName(flow->key, false, clockNames_);
    const auto direction = tr("%1 → %2").arg(launch, capture);
    const auto counts = flow->findings.text(flowStatus());
    flowSelection_->setPlainText(tr("Selected direction · %1").arg(counts) + '\n' + direction);
    flowSelection_->setToolTip(QStringLiteral("<p>%1</p>").arg(direction.toHtmlEscaped()));
    flowSelection_->show();
}

void ClockTopology::openFlowMenu(std::size_t index, const QPoint& position) {
    const auto* flow = displayedFlow(index);
    if (!flow)
        return;
    const auto key = flow->key;
    const auto status = flowStatus();
    const auto count = flow->findings.matching(status).total();
    const auto snapshot = result_;
    QMenu menu(this);
    auto* paths = menu.addAction(tr("Review CDC paths (%1)").arg(count));
    QAction* relation = nullptr;
    std::optional<std::size_t> reverseIndex;
    if (key.launch.valid() && key.capture.valid()) {
        relation = menu.addAction(tr("Review clock relation"));
        if (key.launch != key.capture)
            reverseIndex = flowIndex(reverseFlowKey(key));
    }
    auto* reverse = reverseIndex ? menu.addAction(tr("Show reverse direction")) : nullptr;
    auto* compare = reverseIndex && !comparingFlows() ? menu.addAction(tr("Compare both directions")) : nullptr;
    auto* selectedSvg = menu.addAction(tr("Export this direction as SVG…"));
    selectedSvg->setEnabled(exportAllowed_);
    const auto* choice = menu.exec(position);
    if (!choice || result_ != snapshot || status != flowStatus())
        return;
    const auto* current = displayedFlow(index);
    if (!current || current->key != key)
        return;
    if (choice == paths)
        requestFlow(index);
    else if (choice == reverse) {
        const auto& other = flows_[*reverseIndex];
        const auto available = other.findings.violations ? ClockFlowStatus::Violations : ClockFlowStatus::Review;
        const auto targetStatus = other.findings.matching(status).total() ? status : available;
        selectDisplayedFlow(index);
        focusFlow({other.key, targetStatus});
    } else if (choice == compare) {
        selectDisplayedFlow(index);
        isolateFlow({key, ClockFlowStatus::All}, true);
        showFlow(key);
    } else if (choice == relation || choice == selectedSvg) {
        selectDisplayedFlow(index);
        if (choice == relation)
            emit relationRequested(static_cast<int>(key.launch.index()), static_cast<int>(key.capture.index()));
        else
            chooseSvgDestination(SvgScope::FlowSelection);
    }
}

void ClockTopology::requestFlow(std::size_t index) {
    const auto* flow = displayedFlow(index);
    if (!flow)
        return;
    const ClockFlowScope scope{flow->key, flowStatus()};
    std::vector<std::size_t> paths;
    paths.reserve(flow->findings.matching(scope.status).total());
    for (const auto row : flow->pathIndices) {
        const auto& path = result_->cdc->paths[row];
        if (scope.status == ClockFlowStatus::All || clockFlowFindingStatus(path) == scope.status)
            paths.push_back(path.id);
    }
    if (!paths.empty()) {
        selectDisplayedFlow(index);
        emit cdcFindingsRequested(clockFlowLabel(scope, clockNames_), paths, scope);
    }
}

std::span<const std::size_t> ClockTopology::pageFlows() const {
    const auto first = flowPage_ * kFlowsPerPage;
    if (first >= matchedFlows_.size())
        return {};
    return std::span(matchedFlows_).subspan(first, std::min(kFlowsPerPage, matchedFlows_.size() - first));
}

std::optional<std::size_t> ClockTopology::flowRow(const ClockFlowKey& key) const {
    const auto page = pageFlows();
    const auto row = std::ranges::find_if(page, [&](auto i) { return flows_[i].key == key; });
    return row == page.end() ? std::nullopt : std::optional{static_cast<std::size_t>(row - page.begin())};
}

std::function<void()> ClockTopology::captureReturnView() const {
    const auto view = canvas_->savedView();
    if (!result_ || !canvas_->isVisible() || !view)
        return {};
    const std::weak_ptr<const engine::AnalysisResult> expected = result_;
    const auto generation = drawingGeneration_;
    return [this, expected, generation, view = *view] {
        const auto restore = [this, expected, generation, view] {
            const auto result = expected.lock();
            if (result && result == result_ && generation == drawingGeneration_ && canvas_->isVisible())
                canvas_->restoreView(view);
        };
        restore();
        // Native dock visibility also queues a viewport resize.
        QTimer::singleShot(0, canvas_, restore);
    };
}

void ClockTopology::updateCoverageNoticeHeight() {
    const auto height = coverageNotice_->text().isEmpty() || !coverageNotice_->isVisible() ? 0
        : std::max(0, coverageNotice_->heightForWidth(coverageNotice_->width()));
    if (coverageNotice_->minimumHeight() != height)
        coverageNotice_->setMinimumHeight(height);
}

void ClockTopology::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
    QStringList coverageLinks;
    const auto gaps = coverageGaps(result.get(), &coverageLinks, &coverageCodes_);
    coverageNotice_->setVisible(!gaps.isEmpty());
    coverageNotice_->setText(gaps.isEmpty() ? QString{} :
        tr("<b>Incomplete analysis coverage</b><br>%1<br>"
           "The diagram shows analyzed connections. <a href=\"coverage\">Review unchecked scope in Report</a>")
            .arg(coverageLinks.join(QStringLiteral(" · "))));
    updateCoverageNoticeHeight();
    const auto* before = result_ ? result_->clocks.get() : nullptr;
    const auto* after = result ? result->clocks.get() : nullptr;
    const auto oldRoot = overviewTimingRoot_.valid() ? overviewTimingRoot_
        : diagram_->currentIndex() == kFamilyOverview ? selectedOverviewFamily() : selectedFamily();
    const auto retainedFamily = correspondingClock(before, after, oldRoot);
    const auto retainedClock = correspondingClock(before, after, focusedClock_);
    const auto retainedTimingClock = correspondingClock(before, after, selectedOverviewTimingClock());
    const bool wasFlow = flowDisplayed_;
    const bool wasContext = showingClockContext();
    const bool wholeProject = flowScope_->currentIndex() == 1;
    const auto previousFamilyView = familyViewBeforeContext_;
    auto oldView = canvas_->savedView();
    if (wasContext)
        oldView = previousFamilyView ? std::optional{previousFamilyView->view} : std::nullopt;
    auto anchor = viewedFlow_;
    std::optional<std::size_t> oldRow;
    QPointF oldTreeCenter;
    if (wasFlow) {
        const auto page = pageFlows();
        if (!anchor && !page.empty())
            anchor = flows_[page.front()].key;
        if (anchor)
            oldRow = flowRow(*anchor);
    }
    else if (!cards_.empty()) {
        oldTreeCenter = focusedCard_ ? focusedCard_->sceneBoundingRect().center() : cards_.front().bounds.center();
    }
    if (anchor)
        anchor = correspondingFlow(before, after, *anchor);
    if (viewedFlow_)
        viewedFlow_ = correspondingFlow(before, after, *viewedFlow_);
    if (isolatedFlow_) {
        if (const auto previous = isolatedFlow_->previousSelection)
            isolatedFlow_->previousSelection = correspondingFlow(before, after, *previous);
        const auto key = correspondingFlow(before, after, isolatedFlow_->scope.key);
        if (key && result && result->cdc)
            isolatedFlow_->scope.key = *key;
        else {
            leaveIsolatedFlow();
            anchor = viewedFlow_;
            oldView.reset();
        }
    }
    result_ = std::move(result);
    branches_.clear();
    treeFindingRows_ = std::vector<std::size_t>{};
    treeFindingRowsAreIds_ = true;
    roots_.clear();
    reviewClocks_.clear();
    unconfirmedDriverClocks_.clear();
    flowsCollected_ = false;
    flowFilterDirty_ = true;
    flows_.clear();
    setClockNames(after);
    matchedFlows_.clear();
    const QSignalBlocker block(family_);
    const QSignalBlocker blockDiagram(diagram_);
    const QSignalBlocker blockScope(flowScope_);
    const QSignalBlocker blockOverviewStatus(overviewStatus_);
    if (!result_) {
        const QSignalBlocker blockOverviewSearch(overviewSearch_);
        overviewSearch_->clear();
        overviewStatus_->setCurrentIndex(0);
        const QSignalBlocker blockStatus(flowStatus_);
        const QSignalBlocker blockMode(filterByEndpoint_);
        const QSignalBlocker blockSearch(flowSearch_);
        const QSignalBlocker blockLaunch(launchSearch_);
        const QSignalBlocker blockCapture(captureSearch_);
        const QSignalBlocker blockTreeFilter(treeFilter_);
        flowScope_->setCurrentIndex(0);
        flowStatus_->setCurrentIndex(0);
        filterByEndpoint_->setChecked(false);
        flowSearch_->clear();
        launchSearch_->clear();
        captureSearch_->clear();
        treeFilter_->setCurrentIndex(0);
    }

    if (result_ && result_->clocks) {
        const auto& model = *result_->clocks;
        const auto count = model.clocks.size();
        branches_.resize(count);
        const auto families = clockFamilyMembers(model);

        for (std::size_t i = 0; i < count; ++i) {
            const auto& clock = model.clocks[i];
            auto& branch = branches_[i];
            branch.subtreeUnknownPeriods = clock.periodNs ? 0 : 1;
            branch.parent = families[i].parent;
            branch.root = families[i].root;
            branch.review = !clock.masterTimingKnown() || clock.generatorPeriodUnverified ||
                            (clock.master.valid() && !branch.parent.valid());
        }

        for (std::size_t i = 0; i < count; ++i) {
            const auto id = clock::ClockId{static_cast<std::uint32_t>(i)};
            const auto& branch = branches_[i];
            if (branch.parent.valid())
                branches_[branch.parent.index()].children.push_back(id);
            else
                roots_.push_back(id);
        }
        std::vector<clock::ClockId> order = roots_;
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto id = order[i];
            auto& branch = branches_[id.index()];
            const auto& clk = model.clock(id);
            if (branch.parent.valid())
                branch.review |= branches_[branch.parent.index()].review;
            if (branch.review)
                reviewClocks_.push_back(id);
            if (!clk.ambiguousBlackBoxSources.empty())
                unconfirmedDriverClocks_.push_back(id);
            if (!branch.review && clk.periodNs && std::isfinite(*clk.periodNs) && *clk.periodNs > 0)
                branch.period = clk.periodNs;
            order.insert(order.end(), branch.children.begin(), branch.children.end());
        }
        indexCdcFindings();
        indexBlackBoxSkips();
        for (const auto id : std::views::reverse(order)) {
            auto& branch = branches_[id.index()];
            branch.subtreeHasViolations |= branch.clockFindings.violations > 0;
            branch.subtreeNeedsReview |= branch.clockFindings.review > 0;
            branch.subtreeHasBlackBoxSkips |= branch.clockBlackBoxSkips.count() != 0;
            if (const auto parent = branch.parent; parent.valid()) {
                branches_[parent.index()].subtreeSize += branch.subtreeSize;
                branches_[parent.index()].subtreeUnknownPeriods += branch.subtreeUnknownPeriods;
                branches_[parent.index()].subtreeHasViolations |= branch.subtreeHasViolations;
                branches_[parent.index()].subtreeNeedsReview |= branch.subtreeNeedsReview;
                branches_[parent.index()].subtreeHasBlackBoxSkips |= branch.subtreeHasBlackBoxSkips;
            }
        }
        std::ranges::stable_sort(roots_, [&](auto a, auto b) {
            const auto& left = branches_[a.index()].familyFindings;
            const auto& right = branches_[b.index()].familyFindings;
            const auto priorityA = std::tie(left.violations, left.review);
            const auto priorityB = std::tie(right.violations, right.review);
            if (priorityA != priorityB)
                return priorityA > priorityB;
            if (branches_[a.index()].subtreeSize != branches_[b.index()].subtreeSize)
                return branches_[a.index()].subtreeSize > branches_[b.index()].subtreeSize;
            return model.clock(a).name < model.clock(b).name;
        });
        std::vector<std::size_t> familyIndex(count);
        for (std::size_t i = 0; i < roots_.size(); ++i)
            familyIndex[roots_[i].index()] = i;
        std::ranges::stable_sort(reviewClocks_, {}, [&](auto id) {
            return familyIndex[branches_[id.index()].root.index()];
        });
    }

    const bool hasCdc = result_ && result_->cdc;
    auto* treeChoices = static_cast<QStandardItemModel*>(treeFilter_->model());
    for (const auto choice : {TreeFilter::Findings, TreeFilter::Violations, TreeFilter::Review, TreeFilter::BlackBoxSkips})
        treeChoices->item(treeFilter_->findData(static_cast<int>(choice)))->setEnabled(hasCdc);
    if (!treeChoices->item(treeFilter_->currentIndex())->isEnabled()) {
        const QSignalBlocker blockTreeFilter(treeFilter_);
        treeFilter_->setCurrentIndex(0);
    }
    auto* overviewStatuses = static_cast<QStandardItemModel*>(overviewStatus_->model());
    for (const auto column : {kOverviewViolationsColumn, kOverviewReviewColumn})
        overviewStatuses->item(overviewStatus_->findData(column))->setEnabled(hasCdc);
    const bool hasBlackBoxSkips = std::ranges::any_of(branches_, [](const auto& branch) {
        return branch.familyBlackBoxSkips.count() != 0;
    });
    overviewStatuses->item(overviewStatus_->findData(kOverviewBlackBoxColumn))->setEnabled(hasBlackBoxSkips);
    overviewStatuses->item(overviewStatus_->findData(kOverviewDriverColumn))->setEnabled(!unconfirmedDriverClocks_.empty());
    if (const auto* status = overviewStatuses->item(overviewStatus_->currentIndex()); !status || !status->isEnabled())
        overviewStatus_->setCurrentIndex(0);
    auto* diagramChoices = static_cast<QStandardItemModel*>(diagram_->model());
    diagramChoices->item(0)->setEnabled(!roots_.empty());
    diagramChoices->item(1)->setEnabled(hasCdc);
    diagramChoices->item(kFamilyOverview)->setEnabled(!roots_.empty());
    diagram_->setEnabled(hasCdc || !roots_.empty());
    if ((!hasCdc && diagram_->currentIndex() == 1) ||
        (roots_.empty() && diagram_->currentIndex() == kFamilyOverview) || !result_) {
        diagram_->setCurrentIndex(0);
        flowPage_ = 0;
        viewedFlow_.reset();
    }
    flowScope_->setEnabled(!roots_.empty());
    if (roots_.empty() && hasCdc)
        flowScope_->setCurrentIndex(1);
    const auto retained = retainedClock.valid() ? retainedClock : retainedFamily;
    updateFamilyChoices(retained.valid() ? branches_[retained.index()].root : clock::ClockId{});
    if (isolatedFlow_) {
        collectFlows();
        const auto found = flowIndex(isolatedFlow_->scope.key);
        if (!found || flows_[*found].findings.matching(isolatedFlow_->scope.status).total() == 0 ||
            (comparingFlows() && !flowIndex(reverseFlowKey(isolatedFlow_->scope.key)))) {
            leaveIsolatedFlow();
            anchor = viewedFlow_;
            oldView.reset();
        }
    }
    if (overviewTimingRoot_.valid())
        overviewTimingRoot_ = retainedFamily.valid() && branches_[retainedFamily.index()].root == retainedFamily
            ? retainedFamily : clock::ClockId{};
    drawFamily(anchor, retainedTimingClock);
    const auto filter = treeFilter();
    const bool restoreContext = wasContext && retainedClock.valid() && diagram_->currentIndex() == 0;
    if (restoreContext) {
        selectTreeClock(retainedClock);
        emit clockActivated(retainedClock.index());
    } else if (retainedClock.valid() && diagram_->currentIndex() == 0 &&
               treeIncludes(retainedClock, filter)) {
        locateClock(retainedClock);
    }
    const bool sameFamily = retainedFamily.valid() && selectedFamily() == retainedFamily;
    QPointF familyOffset;
    if (oldView && wasFlow && flowDisplayed_ && (sameFamily || (wholeProject && flowScope_->currentIndex() == 1))) {
        if (oldView->fitAll)
            canvas_->fit();
        else if (oldRow && anchor) {
            if (const auto newRow = flowRow(*anchor)) {
                const auto offset = (static_cast<double>(*newRow) - static_cast<double>(*oldRow)) * kFlowPitch;
                canvas_->restoreView(*oldView, {0, offset});
            }
        }
    }
    else if (oldView && !wasFlow && sameFamily && !cards_.empty()) {
        const auto center = focusedCard_ ? focusedCard_->sceneBoundingRect().center() : cards_.front().bounds.center();
        familyOffset = center - oldTreeCenter;
        if (!restoreContext)
            canvas_->restoreView(*oldView, familyOffset);
    }
    if (restoreContext) {
        showClockContext();
        if (sameFamily && previousFamilyView) {
            auto view = *previousFamilyView;
            view.view.center += familyOffset;
            view.scroll += QPoint(qRound(familyOffset.x() * view.view.scale), qRound(familyOffset.y() * view.view.scale));
            familyViewBeforeContext_ = view;
        }
    }
}

void ClockTopology::drawFamily(std::optional<ClockFlowKey> anchor, clock::ClockId timingSelection) {
    ++drawingGeneration_;
    leaveClockContext();
    focusedClock_ = {};
    focusedCard_ = nullptr;
    familySourceChain_ = nullptr;
    updateTreeSelection();
    cards_.clear();
    links_.clear();
    familySummary_.clear();
    familyLegend_.clear();
    flowDisplayed_ = false;
    for (auto* button : {previousFlowPage_, nextFlowPage_})
        button->hide();
    scene_->clear();
    scene_->setSceneRect({});
    const auto root = selectedFamily();
    review_->setText(tr("Next timing review (%1)").arg(reviewClocks_.size()));
    const bool flows = diagram_->currentIndex() == 1 && result_ && result_->cdc;
    const bool overview = diagram_->currentIndex() == kFamilyOverview;
    const bool tree = !flows && !overview;
    const bool allFamilies = flows && flowScope_->currentIndex() == 1;
    const bool isolated = flows && isolatedFlow_;
    family_->setEnabled(root.valid() && !overview && !allFamilies && !isolated);
    familyControls_->setVisible(!overview);
    clockSearchBar_->setVisible(tree && root.valid());
    zoomControls_->setVisible(!overview);
    overviewToolbarSpace_->setVisible(overview);
    canvas_->setVisible(!overview);
    familyOverviewPane_->setVisible(overview);
    contextView_->setEnabled(false);
    flowFilters_->setVisible(flows && !isolated);
    flowSearch_->setVisible(!filterByEndpoint_->isChecked());
    flowEndpoints_->setVisible(filterByEndpoint_->isChecked());
    restoreFlowFilters_->setVisible(isolated);
    review_->setVisible(tree && !reviewClocks_.empty());
    review_->setEnabled(tree && root.valid() && !reviewClocks_.empty());
    const auto filter = treeFilter();
    const auto status = treeCdcStatus(filter);
    treeFilter_->setVisible(tree && root.valid() && (hasTreeFilters() || filter == TreeFilter::UnknownPeriods));
    updateTreeFindingsButton();
    if (overview) {
        flowSelection_->hide();
        if (overviewTimingRoot_.valid()) {
            showOverviewTiming(timingSelection);
            updateExportButton();
        } else {
            showFamilyOverview();
        }
        return;
    }
    overviewTimingRoot_ = {};
    overviewTimingTable_->clear();
    familyOverviewTable_->clear();
    updateOverviewActions();
    if (flows) {
        drawFlows(allFamilies || isolated ? clock::ClockId{} : root, anchor);
        return;
    }
    flowSelection_->hide();
    canvas_->setColumnHeadings({});
    canvas_->setAccessibleDescription({});
    if (!root.valid()) {
        legend_->setText(tr("No clock sources to draw."));
        updateExportButton();
        return;
    }

    if (!treeIncludes(root, filter)) {
        if (filter == TreeFilter::UnknownPeriods)
            familyLegend_ = tr("All clocks in this family have a reported period.");
        else if (filter == TreeFilter::BlackBoxSkips)
            familyLegend_ = tr("No black-box skips for this clock family.");
        else if (status == ClockFlowStatus::Violations)
            familyLegend_ = tr("No CDC violations for this clock family.");
        else if (status == ClockFlowStatus::Review)
            familyLegend_ = tr("No CDC review paths for this clock family.");
        else
            familyLegend_ = tr("No CDC violations or review paths for this clock family.");
        legend_->setText(familyLegend_);
        updateExportButton();
        return;
    }
    const auto& familyFindings = branches_[root.index()].familyFindings;
    struct Placed {
        clock::ClockId id;
        std::size_t depth;
        std::vector<std::size_t> children;
        double y = 0;
        double shift = 0;
        TreeContour contour{};
    };
    std::vector<Placed> ordered{{root, 0, {}}};
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const auto id = ordered[i].id;
        const auto depth = ordered[i].depth;
        for (const auto child : branches_[id.index()].children) {
            if (treeIncludes(child, filter)) {
                ordered[i].children.push_back(ordered.size());
                ordered.push_back({child, depth + 1, {}});
            }
        }
    }
    std::size_t review = 0;
    std::size_t registers = 0;
    cards_.reserve(ordered.size());
    for (const auto& entry : ordered) {
        review += branches_[entry.id.index()].review;
        registers += result_->clocks->clock(entry.id).registers();
        cards_.push_back(makeClockCard(entry.id, {}, status));
    }

    // Keep sibling order and separate their subtrees only where they share a column.
    for (std::size_t i = ordered.size(); i-- > 0;) {
        auto& entry = ordered[i];
        for (const auto child : entry.children)
            ordered[child].shift = entry.contour.append(std::move(ordered[child].contour));
        if (!entry.children.empty()) {
            const auto& first = ordered[entry.children.front()];
            const auto& last = ordered[entry.children.back()];
            entry.y = std::midpoint(first.y + first.shift, last.y + last.shift);
        }
        entry.contour.addParent(entry.y, cards_[i].bounds.height());
    }

    const double top = ordered.front().contour.top();
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const auto& entry = ordered[i];
        cards_[i].bounds.moveCenter({static_cast<double>(entry.depth) * kColumn + kWidth / 2,
                                     entry.y + entry.shift - top});
        for (const auto child : entry.children)
            ordered[child].shift += entry.shift;
    }
    for (std::size_t i = 0; i < ordered.size(); ++i)
        appendClockLinks(cards_, i, ordered[i].children, links_);

    drawTreeItems(*scene_, cards_, links_);
    familySourceChain_ = addSourceChain(*scene_, {});
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-kMargin, -kMargin, kMargin, kMargin));
    canvas_->fitReadable({scene_->sceneRect().left(), cards_.front().bounds.center().y()});
    if (filter == TreeFilter::BlackBoxSkips) {
        familySummary_ = tr("Black-box coverage · %1 skipped connections · %2 clocks · %3 register assignments")
            .arg(branches_[root.index()].familyBlackBoxSkips.count()).arg(cards_.size()).arg(registers);
    } else if (filter != TreeFilter::AllClocks) {
        const auto label = filter == TreeFilter::Findings ? tr("Findings view") : treeFilter_->currentText();
        familySummary_ = tr("%1 · %2 clocks · %3 register assignments")
            .arg(label).arg(cards_.size()).arg(registers);
    } else {
        familySummary_ = tr("%1 clocks shown · %2 clock-register assignments").arg(cards_.size()).arg(registers);
    }
    const auto findingsLine = result_->cdc && showsFamilyCdcFindings(filter)
        ? QStringLiteral("<br>") + familyFindings.summary(status, SummaryStyle::ReviewLinks) : QString{};
    const auto unconfirmed = std::ranges::count_if(cards_, [](const Card& card) {
        return !card.ambiguousBlackBoxSignals.isEmpty();
    });
    const auto unknownPeriods = unknownPeriodCount(cards_);
    const auto timing = (unconfirmed || unknownPeriods) ? tr("Timing to verify %1").arg(review) : tr("Clocks to verify %1").arg(review);
    const auto sourceReview = unconfirmed ? tr(" · Clocks with unconfirmed drivers %1").arg(unconfirmed) : QString{};
    const auto periodNote = unknownPeriods && filter != TreeFilter::UnknownPeriods
        ? tr(" · <a href=\"%1\">Unknown periods %2</a>").arg(QLatin1StringView(kUnknownPeriodsLink)).arg(unknownPeriods)
        : unknownPeriodNote(unknownPeriods);
    familyLegend_ = tr("<b>%1 families in project</b> &nbsp;·&nbsp; %2 · %3%4<br>%5%6")
                        .arg(roots_.size()).arg(familySummary_.toHtmlEscaped(), timing.toHtmlEscaped(),
                                               sourceReview.toHtmlEscaped() + periodNote, treeLinkLegend(), findingsLine);
    legend_->setText(familyLegend_);
    describeTreeNavigation();
    updateExportButton();
}

QString ClockTopology::timingReviewLabel(clock::ClockId id) const {
    const auto& model = *result_->clocks;
    const auto& clk = model.clock(id);
    using enum clock::MasterTimingIssue;
    switch (clk.masterTimingIssue) {
        case SourcePolarity: return tr("Mixed source polarities");
        case AsyncRegister: return tr("Asynchronous register control");
        case GateControl: return tr("Clock gate control unverified");
        case MuxSelection: return tr("Clock mux selection unverified");
        case FixedSource: return tr("Fixed RTL clock source");
        case NonBinarySource: return tr("Non-binary RTL clock source");
        case UnresolvedSource: return tr("Source or master unresolved");
        case CyclicMaster: return tr("Master clock cycle");
        case UnavailableMaster: return tr("Master clock unavailable");
        case VendorWaveform: return tr("Invalid configured waveform");
        case RegisterPeriodConflict: return tr("Period conflicts with capture rate");
        case RegisterCapturePeriod: return tr("Register capture period unverified");
        case None: break;
    }

    const auto parent = branches_[id.index()].parent;
    if (clk.master.valid() && !parent.valid())
        return clk.master.index() < model.clocks.size() ? tr("Master clock cycle") : tr("Master clock unavailable");
    // A generator period flag can already include uncertainty propagated from the master.
    if (parent.valid() && branches_[parent.index()].review &&
        (!clk.generatorPeriodUnverified || model.clock(parent).generatorPeriodUnverified))
        return tr("Upstream timing unverified");
    return tr("Generator period unverified");
}

ClockTopology::Card ClockTopology::makeClockCard(clock::ClockId id, QPointF center, ClockFlowStatus status) const {
    const auto& model = *result_->clocks;
    const auto& clk = model.clock(id);
    const auto& branch = branches_[id.index()];
    const auto type = !clk.source.valid() && clk.kind == clock::ClockKind::Constraint ? tr("Virtual clock")
        : branch.parent.valid() ? tr("Derived · %1").arg(str(clock::toString(clk.kind)))
                                : tr("Root · %1").arg(str(clock::toString(clk.kind)));
    auto issue = branch.review ? timingReviewLabel(id) : QString{};
    const auto& label = branch.review ? issue : type;
    const auto kind = QFontMetrics(diagramFont(kKindSize, true)).elidedText(label, Qt::ElideRight, kClockNameWidth);
    const auto period = branch.period ? tr("%1 MHz · %2 ns").arg(textNumber(1000.0 / *branch.period),
                                                                 textNumber(*branch.period))
        : clk.periodNs ? tr("Period unverified") : tr("Period unknown");
    const auto timing = tr("%1 · %2 regs").arg(period).arg(clk.registers());
    const auto findings = branch.clockFindings.matching(status);
    const bool hasFindings = findings.total() != 0;
    const bool hasOpaqueSources = !clk.blackBoxSources.empty() || !clk.ambiguousBlackBoxSources.empty();
    const auto blackBoxSkips = branch.clockBlackBoxSkips.count();
    QRectF bounds(0, 0, kWidth, kHeight + (hasFindings ? kFindingsHeight : 0) +
                                     (hasOpaqueSources ? kBlackBoxLabelHeight : 0) +
                                     (blackBoxSkips ? kBlackBoxLabelHeight : 0));
    bounds.moveCenter(center);
    QString tip = clockNames_[id.index()] + '\n' + label + '\n' + timing;
    if (hasFindings)
        tip += '\n' + findings.text(status);
    if (blackBoxSkips)
        tip += tr("\nBlack-box skips at this clock %1").arg(blackBoxSkips);
    if (branch.review)
        tip += '\n' + type;
    if (!clk.sourceName.empty())
        tip += tr("\nSource %1").arg(str(clk.sourceName));
    std::map<std::pair<std::string_view, std::string_view>, QStringList> owners;
    for (const auto& source : clk.blackBoxSources)
        owners[{source.instance, source.module}].append(str(source.signalName));

    QStringList blackBoxSourceLines;
    for (const auto& [owner, outputSignals] : owners) {
        const auto sourceLine = tr("%1 (%2) → %3").arg(str(owner.first), str(owner.second),
                                                       outputSignals.join(QStringLiteral(", ")));
        tip += tr("\nBlack-box source %1").arg(sourceLine);
        blackBoxSourceLines << sourceLine;
    }
    QStringList ambiguousBlackBoxSignals;
    for (const auto& source : clk.ambiguousBlackBoxSources) {
        const auto signal = str(source.signalName);
        tip += tr("\nBlack-box driver unconfirmed · %1").arg(signal);
        ambiguousBlackBoxSignals << signal;
    }
    QString blackBoxLabel;
    if (hasOpaqueSources) {
        const auto sourceLabel = !ambiguousBlackBoxSignals.isEmpty() ? tr("Black-box driver unconfirmed")
            : owners.size() == 1 ? tr("Black box · %1").arg(str(owners.begin()->first.first))
                                 : tr("%n black-box instances", nullptr, static_cast<int>(owners.size()));
        blackBoxLabel = QFontMetrics(diagramFont(kDetailSize)).elidedText(sourceLabel, Qt::ElideMiddle, kClockNameWidth);
    }
    if (clk.master.valid() && clk.master.index() < model.clocks.size()) {
        tip += tr("\nMaster %1").arg(clockNames_[clk.master.index()]);
        const auto& why = model.reason(clk.master, id);
        if (!why.empty())
            tip += '\n' + str(why);
    }
    if (branch.review && clk.periodNs)
        tip += tr("\nReported value %1 ns").arg(textNumber(*clk.periodNs));
    if (!clk.definedAt.file.empty())
        tip += '\n' + str(toString(clk.definedAt));
    return {id, bounds, clockLabels_[id.index()], kind, timing, tip, std::move(blackBoxLabel),
            std::move(blackBoxSourceLines), std::move(ambiguousBlackBoxSignals), blackBoxSkips, findings,
            std::move(issue), std::nullopt};
}

std::vector<ClockTopology::FindingBadge> ClockTopology::treeBadges(const Findings& findings, QRectF card) {
    std::vector<FindingBadge> badges;
    if (!findings.total())
        return badges;

    const QFontMetricsF metrics(diagramFont(kFindingBadgeSize, true));
    constexpr double gap = 6;
    constexpr double padding = 6;
    const double available = card.width() - 2 * kInset;
    const bool mixed = findings.violations && findings.review;
    const double violationLimit = mixed ? (available - gap) * 0.56 : available;
    double left = card.left() + kInset;
    const auto add = [&](const QString& text, double limit, const char* color, const char* fill) {
        auto label = metrics.elidedText(text, Qt::ElideMiddle, limit - 2 * padding);
        const QRectF bounds(left, card.top() + kFindingBadgeTop,
                            metrics.horizontalAdvance(label) + 2 * padding, kFindingBadgeHeight);
        const QPointF baseline(left + padding, bounds.center().y() + (metrics.ascent() - metrics.descent()) / 2);
        badges.push_back({bounds, baseline, std::move(label), color, fill});
        left = bounds.right() + gap;
    };
    if (findings.violations)
        add(tr("Violations %1").arg(findings.violations), violationLimit, kViolation, kViolationFill);
    if (findings.review)
        add(tr("Review %1").arg(findings.review), card.right() - kInset - left, kReview, kReviewFill);
    return badges;
}

void ClockTopology::drawTreeItems(QGraphicsScene& scene, std::span<Card> cards, std::span<const Link> links) const {
    const auto kindFont = diagramFont(kKindSize, true);
    const auto nameFont = diagramFont(kNameSize, true);
    const auto detailsFont = diagramFont(kDetailSize);
    const auto badgeFont = diagramFont(kFindingBadgeSize, true);
    const auto coverageFont = diagramFont(kDetailSize, true);
    for (const auto& link : links) {
        const QColor color(link.color());
        const auto style = link.kind == Link::Kind::Review ? Qt::DashLine : Qt::SolidLine;
        scene.addLine(link.line, QPen(color, link.width(), style));
        if (link.kind != Link::Kind::Trunk)
            scene.addPolygon(arrowHead(link.line.p2()), Qt::NoPen, color);
    }

    for (auto& card : cards) {
        const auto& branch = branches_[card.id.index()];
        const auto [stroke, fill] = cardColors(branch.review, !branch.parent.valid());
        QPainterPath outline;
        outline.addRoundedRect(card.bounds, 7, 7);
        const auto width = card.id == focusedClock_ ? kFocusedOutline : kCardOutline;
        auto* box = scene.addPath(outline, QPen(QColor(stroke), width), QColor(fill));
        card.item = box;
        box->setData(SchematicCanvas::kNodeIdRole, QVariant::fromValue<qulonglong>(card.id.index()));
        box->setToolTip(card.tooltip.toHtmlEscaped().replace('\n', QStringLiteral("<br>")));
        const auto add = [&](const QString& text, const QFont& type, const char* color, double baseline) {
            auto* item = new QGraphicsSimpleTextItem(text, box);
            item->setFont(type);
            item->setBrush(QColor(QString::fromLatin1(color)));
            item->setPos(card.bounds.left() + kInset, card.bounds.top() + baseline - QFontMetricsF(type).ascent());
        };
        add(card.kind, kindFont, branch.review ? kReview : kKnown, kKindBaseline);
        for (qsizetype i = 0; i < card.name.size(); ++i)
            add(card.name[i], nameFont, kInk, nameBaseline(card.name, i));
        add(card.timing, detailsFont, kDetail, kTimingBaseline);
        const auto lastLine = card.bounds.height() - kBlackBoxLabelBottom;
        if (!card.blackBoxLabel.isEmpty())
            add(card.blackBoxLabel, detailsFont, card.ambiguousBlackBoxSignals.isEmpty() ? kKnown : kReview,
                lastLine - (card.blackBoxSkips ? kBlackBoxLabelHeight : 0));
        if (card.blackBoxSkips)
            add(tr("Black-box skips %1").arg(card.blackBoxSkips), coverageFont, kDetail, lastLine);
        for (const auto& badge : treeBadges(card.findings, card.bounds)) {
            QPainterPath background;
            background.addRoundedRect(badge.bounds, 7, 7);
            auto* shape = new QGraphicsPathItem(background, box);
            shape->setPen(Qt::NoPen);
            shape->setBrush(QColor(badge.fill));
            auto* label = new QGraphicsSimpleTextItem(badge.text, box);
            label->setFont(badgeFont);
            label->setBrush(QColor(badge.color));
            label->setPos(badge.baseline - QPointF(0, QFontMetricsF(badgeFont).ascent()));
        }
    }
}

void ClockTopology::appendClockLinks(std::span<Card> cards, std::size_t sourceIndex, std::span<const std::size_t> targets,
                                     std::vector<Link>& links) const {
    const auto& source = cards[sourceIndex];
    const auto start = QPointF(source.bounds.right(), source.bounds.center().y());
    const double trunkX = start.x() + (kColumn - kWidth) / 2;
    if (targets.size() > 1) {
        const auto firstY = cards[targets.front()].bounds.center().y();
        const auto lastY = cards[targets.back()].bounds.center().y();
        links.push_back({{start, {trunkX, start.y()}}, Link::Kind::Trunk});
        links.push_back({{trunkX, firstY, trunkX, lastY}, Link::Kind::Trunk});
    }
    for (const auto index : targets) {
        auto& target = cards[index];
        const auto end = QPointF(target.bounds.left(), target.bounds.center().y());
        const auto from = targets.size() == 1 ? start : QPointF(trunkX, end.y());
        const auto kind = branches_[target.id.index()].review ? Link::Kind::Review : Link::Kind::Source;
        links.push_back({{from, end}, kind});
        target.incoming = Card::IncomingLink{sourceIndex, from.x()};
    }
}

std::vector<QPolygonF> ClockTopology::sourceChain(std::span<const Card> cards, clock::ClockId selected) {
    std::vector<QPolygonF> routes;
    auto target = std::ranges::find(cards, selected, &Card::id);
    while (target != cards.end() && target->incoming) {
        const auto [sourceIndex, branchX] = *target->incoming;
        const auto source = cards.begin() + static_cast<std::ptrdiff_t>(sourceIndex);
        const QPointF start(source->bounds.right(), source->bounds.center().y());
        const QPointF end(target->bounds.left(), target->bounds.center().y());
        QPolygonF route{start};
        if (branchX != start.x()) {
            route << QPointF(branchX, start.y());
            if (start.y() != end.y())
                route << QPointF(branchX, end.y());
        }
        route << end;
        routes.push_back(std::move(route));
        target = source;
    }
    return routes;
}

ClockTopology::FocusedTree ClockTopology::focusedTree() const {
    const auto& branch = branches_[focusedClock_.index()];
    const bool hasParent = branch.parent.valid();
    const double selectedX = hasParent ? kColumn : 0;
    const auto children = branch.children.size();
    FocusedTree tree;
    tree.cards.reserve(children + 2);
    const auto place = [&](clock::ClockId id, double x) -> Card& {
        return tree.cards.emplace_back(makeClockCard(id, {x + kWidth / 2, 0}));
    };
    if (hasParent) {
        tree.columns << tr("Direct source");
        place(branch.parent, 0);
    }
    tree.columns << tr("Selected clock");
    const auto selectedIndex = tree.cards.size();
    auto& selected = place(focusedClock_, selectedX);
    if (children)
        tree.columns << tr("Directly derived");
    std::vector<std::size_t> targets;
    targets.reserve(children);
    for (const auto child : branch.children) {
        auto& card = place(child, selectedX + kColumn);
        if (!targets.empty())
            card.bounds.moveTop(tree.cards[targets.back()].bounds.bottom() + kRowGap);
        targets.push_back(tree.cards.size() - 1);
    }
    if (!targets.empty()) {
        const auto y = std::midpoint(tree.cards[targets.front()].bounds.center().y(),
                                     tree.cards[targets.back()].bounds.center().y());
        selected.bounds.moveCenter({selected.bounds.center().x(), y});
        if (hasParent)
            tree.cards.front().bounds.moveCenter({kWidth / 2, y});
    }
    if (hasParent)
        appendClockLinks(tree.cards, 0, std::array{selectedIndex}, tree.links);
    appendClockLinks(tree.cards, selectedIndex, targets, tree.links);
    for (const auto& card : tree.cards)
        tree.bounds = tree.bounds.united(card.bounds);
    tree.bounds.adjust(-kMargin, -kMargin, kMargin, kMargin);
    return tree;
}

bool ClockTopology::showingClockContext() const {
    return canvas_->scene() == contextScene_;
}

void ClockTopology::describeTreeNavigation() {
    if (showingClockContext()) {
        canvas_->setAccessibleDescription(tr("Use Left for the source clock, Right for the first derived clock, "
                                             "and Return to open the selected clock's CDC findings. "
                                             "The blue highlight shows the selected clock's direct source."));
    } else if (!cards_.empty() && treeFilter() == TreeFilter::BlackBoxSkips) {
        canvas_->setAccessibleDescription(tr("Use the arrow keys to browse clock sources and Return to review black-box skips "
                                             "at the selected clock."));
    } else if (!cards_.empty()) {
        canvas_->setAccessibleDescription(tr("Use Left and Right to follow source and derived clocks, Up and Down to "
                                             "move in one column, and Return to open the selected clock's CDC findings. "
                                             "The blue highlight traces the selected clock's source chain."));
    } else {
        canvas_->setAccessibleDescription({});
    }
}

std::size_t ClockTopology::unknownPeriodCount(std::span<const Card> cards) const {
    return static_cast<std::size_t>(std::ranges::count_if(cards, [this](const Card& card) {
        return !result_->clocks->clock(card.id).periodNs.has_value();
    }));
}

QString ClockTopology::unknownPeriodNote(std::size_t count) {
    return count ? tr(" · Unknown periods %1").arg(count) : QString{};
}

QString ClockTopology::clockContextSummary() const {
    const auto& branch = branches_[focusedClock_.index()];
    return tr("Direct sources %1 · Directly derived %2")
        .arg(branch.parent.valid() ? 1 : 0).arg(branch.children.size());
}

QString ClockTopology::treeLinkLegend() const {
    return tr("<b style='color:%1'>━</b> Source link &nbsp;&nbsp; <b style='color:%2'>┄</b> Timing to verify")
        .arg(QString::fromLatin1(kEdge), QString::fromLatin1(kReview));
}

void ClockTopology::showClockContext() {
    if (!focusedClock_.valid())
        return;
    if (!showingClockContext() && !cards_.empty()) {
        if (const auto view = canvas_->savedView()) {
            const QPoint scroll(canvas_->horizontalScrollBar()->value(), canvas_->verticalScrollBar()->value());
            familyViewBeforeContext_ = FamilyViewState{*view, canvas_->size(), canvas_->sceneRect(), scroll};
        }
    }

    auto tree = focusedTree();
    contextScene_->clear();
    drawTreeItems(*contextScene_, tree.cards, tree.links);
    addSourceChain(*contextScene_, sourceChain(tree.cards, focusedClock_));
    std::vector<SchematicCanvas::ColumnHeading> headings;
    for (qsizetype i = 0; i < tree.columns.size(); ++i)
        headings.push_back({static_cast<double>(i) * kColumn + kInset, kWidth - 2 * kInset, tree.columns[i]});
    contextScene_->setSceneRect(tree.bounds);
    const auto selected = std::ranges::find(tree.cards, focusedClock_, &Card::id);
    canvas_->setScene(contextScene_);
    canvas_->setColumnHeadings(std::move(headings));
    describeTreeNavigation();
    treeFilter_->hide();
    updateTreeSelection();

    auto legend = (clockContextSummary() + unknownPeriodNote(unknownPeriodCount(tree.cards))).toHtmlEscaped();
    const auto unconfirmed = std::ranges::count_if(tree.cards, [](const Card& card) {
        return !card.ambiguousBlackBoxSignals.isEmpty();
    });
    if (unconfirmed)
        legend += tr(" · Clocks with unconfirmed drivers %1").arg(unconfirmed).toHtmlEscaped();
    if (result_->cdc) {
        const auto& findings = branches_[focusedClock_.index()].clockFindings;
        legend += QStringLiteral("<br>") + findings.summary(ClockFlowStatus::All, SummaryStyle::ReviewLinks);
    }
    legend += QStringLiteral("<br>") + treeLinkLegend();
    legend_->setText(legend);
    const auto filter = treeFilter();
    contextView_->setEnabled(true);
    contextView_->setText(filter == TreeFilter::UnknownPeriods ? tr("Back to unknown periods")
        : filter == TreeFilter::BlackBoxSkips ? tr("Back to black-box view")
        : filter != TreeFilter::AllClocks ? tr("Back to findings view") : tr("Back to full family"));
    contextView_->setToolTip(filter != TreeFilter::AllClocks ? tr("Restore the filtered clock family view")
                                     : tr("Restore the full clock family view"));
    updateTreeFindingsButton();
    updateExportButton();
    layout()->activate();
    const auto selectedBounds = selected->item->sceneBoundingRect();
    canvas_->fitWidth(selectedBounds.center().y(), selectedBounds.height());
}

void ClockTopology::leaveClockContext() {
    if (!showingClockContext())
        return;
    canvas_->setScene(scene_);
    canvas_->setColumnHeadings({});
    describeTreeNavigation();
    treeFilter_->setVisible(hasTreeFilters() || treeFilter() == TreeFilter::UnknownPeriods);
    contextScene_->clear();
    legend_->setText(familyLegend_);
    if (!focusedCard_)
        focusedClock_ = {};
    updateTreeSelection();
    contextView_->setEnabled(focusedCard_ != nullptr);
    contextView_->setText(tr("Direct connections"));
    contextView_->setToolTip(tr("Show the selected clock, its direct source and its directly derived clocks"));
    updateTreeFindingsButton();
    updateExportButton();
    layout()->activate();
    if (familyViewBeforeContext_) {
        const auto& saved = *familyViewBeforeContext_;
        canvas_->restoreView(saved.view);
        // The scroll bars can be laid out after centerOn() when switching scenes.
        if (!saved.view.fitAll && saved.size == canvas_->size() && saved.bounds == canvas_->sceneRect()) {
            canvas_->horizontalScrollBar()->setValue(saved.scroll.x());
            canvas_->verticalScrollBar()->setValue(saved.scroll.y());
        }
    } else if (!cards_.empty()) {
        canvas_->fitReadable({scene_->sceneRect().left(), cards_.front().bounds.center().y()});
    }
    familyViewBeforeContext_.reset();
}

void ClockTopology::updateTreeFindingsButton() {
    const auto id = selectedFamily();
    const bool hasFindings = diagram_->currentIndex() == 0 && !showingClockContext() &&
        showsFamilyCdcFindings(treeFilter()) && id.valid() && id.index() < branches_.size() &&
        branches_[id.index()].familyFindings.matching(displayedTreeStatus()).total() > 0;
    cdcFindings_->setVisible(hasFindings);
    cdcFindings_->setEnabled(hasFindings);
}

void ClockTopology::drawFlows(clock::ClockId root, std::optional<ClockFlowKey> anchor) {
    collectFlows();
    if (flowFilterDirty_)
        matchFlows(root);
    const auto status = flowStatus();
    if (matchedFlows_.empty()) {
        flowSelection_->hide();
        canvas_->setColumnHeadings({});
        canvas_->setAccessibleDescription({});
        viewedFlow_.reset();
        flowPage_ = 0;
        if (status != ClockFlowStatus::All || !flowQuery().isEmpty())
            legend_->setText(tr("No CDC flows match these filters."));
        else if (root.valid())
            legend_->setText(tr("No CDC violations or review paths for this clock family."));
        else
            legend_->setText(tr("No CDC violations or review paths in this project."));
        updateExportButton();
        return;
    }

    if (anchor) {
        const auto retained = std::ranges::find_if(matchedFlows_, [&](std::size_t i) { return flows_[i].key == *anchor; });
        if (retained != matchedFlows_.end())
            flowPage_ = static_cast<std::size_t>(retained - matchedFlows_.begin()) / kFlowsPerPage;
        else
            viewedFlow_.reset();
    }
    flowPage_ = std::min(flowPage_, (matchedFlows_.size() - 1) / kFlowsPerPage);
    const auto first = flowPage_ * kFlowsPerPage;
    const auto end = std::min(first + kFlowsPerPage, matchedFlows_.size());
    const bool paged = matchedFlows_.size() > kFlowsPerPage;
    previousFlowPage_->setVisible(paged);
    previousFlowPage_->setEnabled(first != 0);
    nextFlowPage_->setVisible(paged);
    nextFlowPage_->setEnabled(end < matchedFlows_.size());
    const auto rows = flowRows(pageFlows(), root);
    const auto diagram = flowDiagram(root);
    auto summary = flowSummary(diagram, rows, first, matchedFlows_.size(), SummaryStyle::Badges);
    if (comparingFlows())
        summary << tr("Both directions · All findings");
    else if (isolatedFlow_)
        summary << (diagram.filters.isEmpty() ? tr("Selected clock direction")
                                             : tr("Selected clock direction · %1").arg(diagram.filters.toHtmlEscaped()));
    legend_->setText(summary.join(QStringLiteral("<br>")));
    flowDisplayed_ = true;
    canvas_->setAccessibleDescription(tr("Use Up and Down to select a direction, Home and End to jump, and Return to open its paths."));
    (void)renderFlowPage(diagram, rows, first, matchedFlows_.size(), scene_);
    canvas_->setColumnHeadings({
        {kMargin + kInset, kClockNameWidth, tr("Launch")},
        {kFlowCaptureX + kInset, kClockNameWidth, tr("Capture")},
    });
    const auto selected = viewedFlow_ ? flowRow(*viewedFlow_) : std::nullopt;
    showFlowSelection(selected ? &flows_[rows[*selected].index] : nullptr);
    updateExportButton();
    layout()->activate();
    if (selected) {
        const auto bounds = highlightedFlowBounds(*selected);
        canvas_->fitWidth(bounds.center().y(), bounds.height());
    } else {
        canvas_->fitWidth();
    }
}

ClockTopology::FlowDiagram ClockTopology::flowDiagram(clock::ClockId root) const {
    const auto status = flowStatus();
    QStringList filters;
    if (status != ClockFlowStatus::All)
        filters << flowStatus_->itemText(flowStatus_->findData(static_cast<int>(status)));
    if (comparingFlows()) {
        filters << tr("All findings");
    } else if (!isolatedFlow_) {
        const auto query = flowQuery();
        if (!query.either.isEmpty())
            filters << tr("Clock search %1").arg(query.either);
        if (!query.launch.isEmpty())
            filters << tr("Launch clock search %1").arg(query.launch);
        if (!query.capture.isEmpty())
            filters << tr("Capture clock search %1").arg(query.capture);
    }
    const auto title = comparingFlows() ? tr("CDC direction comparison")
        : isolatedFlow_ ? tr("Selected CDC direction")
        : root.valid() ? tr("CDC flows for %1").arg(clockNames_[root.index()]) : tr("Project CDC flows");
    return {title, filters.join(QStringLiteral(" · ")), matchedFindings_, status};
}

std::vector<ClockTopology::FlowRow> ClockTopology::flowRows(std::span<const std::size_t> indices, clock::ClockId root) const {
    const auto member = [&](clock::ClockId id) {
        return id.valid() && (!root.valid() || branches_[id.index()].root == root);
    };
    const auto nameFont = diagramFont(kNameSize, true);
    const auto label = [&](clock::ClockId id, const QString& name) {
        return id.valid() ? clockLabels_[id.index()] : nameLines(name, nameFont);
    };
    std::vector<FlowRow> rows;
    rows.reserve(indices.size());
    for (const auto index : indices) {
        const auto& flow = flows_[index];
        const auto launch = clockFlowEndpointName(flow.key, true, clockNames_);
        const auto capture = clockFlowEndpointName(flow.key, false, clockNames_);
        rows.push_back({index, flow.key, launch, capture, label(flow.key.launch, launch), label(flow.key.capture, capture),
                        flow.findings, member(flow.key.launch), member(flow.key.capture), viewedFlow_ == flow.key});
    }
    return rows;
}

QStringList ClockTopology::flowSummary(const FlowDiagram& diagram, std::span<const FlowRow> rows,
                                       std::size_t first, std::size_t total, SummaryStyle style) {
    const auto directions = tr("Directions %1–%2 of %3").arg(first + 1).arg(first + rows.size()).arg(total);
    const auto totals = diagram.totals.summary(diagram.status, style);
    if (rows.size() == total)
        return {tr("%1 · %2").arg(directions, totals)};

    Findings page;
    for (const auto& row : rows) {
        page.violations += row.findings.violations;
        page.review += row.findings.review;
    }
    return {tr("%1 · This page · %2").arg(directions, page.summary(diagram.status, style)),
            tr("All matching directions · %1").arg(totals)};
}

QByteArray ClockTopology::renderFlowPage(const FlowDiagram& diagram, std::span<const FlowRow> rows, std::size_t first,
                                         std::size_t total, QGraphicsScene* scene, FlowSvgMode svgMode) {
    constexpr auto gap = kFlowGap;
    constexpr auto captureX = kFlowCaptureX;
    constexpr auto width = kFlowWidth;
    constexpr int badgeSize = 15;
    constexpr double badgeHeight = 21;
    constexpr double badgeSpacing = 3;
    constexpr double badgePadding = 9;
    const bool indexed = svgMode == FlowSvgMode::DirectionIndex;
    const double rowTop = scene ? kFlowCanvasTop : kFlowSvgTop;
    const auto bounds = QRectF(0, 0, width, rowTop + static_cast<double>(rows.size()) * kFlowPitch + 6);
    SvgClockNames fullNames(width);
    std::optional<DiagramSvg> svg;
    if (!scene) {
        const auto launch = rows.size() == 1 ? tr("Launch clock") : QString{};
        const auto capture = rows.size() == 1 ? tr("Capture clock") : QString{};
        for (const auto& row : rows) {
            fullNames.add(row.launch, row.launchLabel, launch);
            fullNames.add(row.capture, row.captureLabel, capture);
        }
        auto header = flowSummary(diagram, rows, first, total);
        if (!diagram.filters.isEmpty())
            header << diagram.filters;
        constexpr int titleSize = 22;
        constexpr double titlePitch = 27;
        const auto titleLines = wrapSvgText(diagram.title, diagramFont(titleSize, true), kFlowTextWidth);
        const auto metadataFont = diagramFont(kDetailSize);
        std::vector<QStringList> metadata;
        metadata.reserve(static_cast<std::size_t>(header.size()));
        qsizetype metadataLineCount = 0;
        for (const auto& label : header) {
            const auto& lines = metadata.emplace_back(wrapSvgText(label, metadataFont, kFlowTextWidth));
            metadataLineCount += lines.size();
        }
        const double extraTitle = titlePitch * static_cast<double>(titleLines.size() - 1);
        const double extraMetadata = kFlowMetadataPitch * static_cast<double>(metadataLineCount - 1);
        auto svgBounds = bounds;
        svgBounds.setTop(-73 - extraTitle - extraMetadata);
        svgBounds.setBottom(bounds.bottom() + fullNames.height());
        svg.emplace(svgBounds, diagram.title, header.join(QStringLiteral(" · ")));
        const QPointF titleBaseline(kMargin, -39 - extraTitle - extraMetadata);
        if (titleLines.size() > 1)
            svg->wrappedText(titleLines, titleBaseline, titlePitch, titleSize, kInk, true,
                             QStringLiteral("flow-svg-title"));
        else
            svg->text(diagram.title, titleBaseline, titleSize, kInk, true);
        QPointF baseline(kMargin, -16 - extraMetadata);
        for (const auto& lines : metadata) {
            if (lines.size() > 1)
                svg->wrappedText(lines, baseline, kFlowMetadataPitch, kDetailSize, kDetail, false,
                                 QStringLiteral("flow-svg-note"));
            else if (!lines.isEmpty())
                svg->text(lines.front(), baseline, kDetailSize, kDetail);
            baseline.ry() += kFlowMetadataPitch * static_cast<double>(lines.size());
        }
        svg->line({kMargin, -4, width - kMargin, -4}, kTrunk, 0.7);
        const auto headingClass = indexed ? QStringLiteral("flow-column-heading") : QString{};
        svg->text(tr("Launch"), {kMargin + kInset, 29}, kDetailSize, kDetail, true, headingClass);
        svg->text(tr("Capture"), {captureX + kInset, 29}, kDetailSize, kDetail, true, headingClass);
    }

    const auto text = [&](const QString& value, QPointF baseline, int size, const char* color, bool bold,
                          QGraphicsItem* parent) {
        if (scene) {
            const auto font = diagramFont(size, bold);
            auto* item = scene->addSimpleText(value, font);
            item->setParentItem(parent);
            item->setBrush(QColor(color));
            item->setPos(baseline - QPointF(0, QFontMetricsF(font).ascent()));
        } else {
            svg->text(value, baseline, size, color, bold);
        }
    };
    const auto flowStroke = [&](QLineF line, const char* color, bool dashed, QGraphicsItem* row) {
        if (scene) {
            QPen pen(QColor(color), kFlowStrokeWidth, Qt::SolidLine, Qt::FlatCap);
            if (dashed)
                pen.setDashPattern({kReviewDashLength / kFlowStrokeWidth, kReviewDashGap / kFlowStrokeWidth});
            scene->addLine(line, pen)->setParentItem(row);
        } else {
            svg->line(line, color, kFlowStrokeWidth, dashed);
        }
    };
    const QFontMetricsF badgeMetrics(diagramFont(badgeSize, true));
    const auto badge = [&](const QString& value, double top, const char* color, const char* fill,
                           QGraphicsItem* row) {
        const auto label = badgeMetrics.elidedText(value, Qt::ElideMiddle, gap - 4 * badgePadding);
        const auto labelWidth = badgeMetrics.horizontalAdvance(label);
        const double badgeWidth = std::max(138.0, labelWidth + 2 * badgePadding);
        const double center = captureX - gap / 2;
        const QRectF rect(center - badgeWidth / 2, top, badgeWidth, badgeHeight);
        if (scene) {
            QPainterPath shape;
            shape.addRoundedRect(rect, 7, 7);
            scene->addPath(shape, Qt::NoPen, QColor(fill))->setParentItem(row);
        } else {
            svg->rect(rect, QString::fromLatin1(fill), QStringLiteral("none"));
        }
        const double baseline = rect.center().y() + (badgeMetrics.ascent() - badgeMetrics.descent()) / 2;
        text(label, {center - labelWidth / 2, baseline}, badgeSize, color, true, row);
    };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& direction = rows[i];
        const auto findings = direction.findings.matching(diagram.status);
        const auto counts = findings.text(diagram.status);
        const auto tip = tr("%1 → %2").arg(direction.launch, direction.capture) + '\n' + counts;
        const auto rect = flowRowBounds(rowTop, i);
        const auto y = rect.top();
        QGraphicsRectItem* row = nullptr;
        if (scene) {
            row = scene->addRect(rect);
            row->setData(kFlowBoundsRole, rect);
            paintFlowSelection(*row, direction.selected);
            row->setData(SchematicCanvas::kNodeIdRole, QVariant::fromValue<qulonglong>(direction.index));
            row->setToolTip(tip.toHtmlEscaped().replace('\n', QStringLiteral("<br>")));
        } else {
            svg->startGroup(tip, indexed ? directionAnchor(first + i) : QString{});
            if (indexed)
                svg->rect(flowSelectionBounds(rect), QStringLiteral("none"), QStringLiteral("none"),
                          kCardOutline, QStringLiteral("flow-target"));
            else if (direction.selected)
                svg->rect(flowSelectionBounds(rect), QString::fromLatin1(kKnownFill), QString::fromLatin1(kKnown),
                          kFlowSelectionOutline, QStringLiteral("flow-selection"));
        }

        const auto card = [&](double x, const QStringList& lines, bool member) {
            const auto color = QString::fromLatin1(member ? kKnown : kTrunk);
            const auto fill = QString::fromLatin1(member ? kKnownFill : kDerivedFill);
            const QRectF rect(x, y, kWidth, kFlowHeight);
            if (scene) {
                QPainterPath outline;
                outline.addRoundedRect(rect, 7, 7);
                scene->addPath(outline, QPen(QColor(color), 1.7), QColor(fill))->setParentItem(row);
            } else {
                svg->rect(rect, fill, color);
            }
            for (qsizetype line = 0; line < lines.size(); ++line) {
                const double baseline = lines.size() == 1 ? 37 : 27 + 19 * static_cast<double>(line);
                text(lines[line], {x + kInset, y + baseline}, kNameSize, kInk, true, row);
            }
        };
        const auto color = findings.color();
        const bool reviewOnly = findings.violations == 0;
        const bool mixed = findings.violations && findings.review;
        const auto from = QPointF(kMargin + kWidth, y + 54);
        const auto to = QPointF(captureX, y + 54);
        flowStroke({from, to}, color, reviewOnly, row);
        if (mixed) {
            // Both verdicts belong to the same direction. End the review stroke at the same arrowhead.
            flowStroke({from + QPointF(0, kArrowHeadHalfHeight),
                        to + QPointF(-kArrowHeadDepth, kArrowHeadHalfHeight)}, kReview, true, row);
        }
        if (scene)
            scene->addPolygon(arrowHead(to), Qt::NoPen, QColor(color))->setParentItem(row);
        else
            svg->arrow(to, color);
        const double badgeTop = y + (mixed ? 3 : 15);
        if (findings.violations)
            badge(findings.text(ClockFlowStatus::Violations), badgeTop, kViolation, kViolationFill, row);
        if (findings.review)
            badge(findings.text(ClockFlowStatus::Review), badgeTop + (mixed ? badgeHeight + badgeSpacing : 0),
                  kReview, kReviewFill, row);
        card(kMargin, direction.launchLabel, direction.launchMember);
        card(captureX, direction.captureLabel, direction.captureMember);
        if (svg)
            svg->endGroup();
    }
    if (scene) {
        scene->setSceneRect(bounds);
        return {};
    }
    fullNames.draw(*svg, bounds.bottomLeft(), tr("Full clock names"));
    return svg->finish();
}

void ClockTopology::updateExportButton() {
    QMenu* menu = nullptr;
    const bool treeAvailable = diagram_->currentIndex() == 0 && !roots_.empty();
    const bool overviewAvailable = diagram_->currentIndex() == kFamilyOverview && !roots_.empty();
    const bool timingAvailable = overviewAvailable && overviewTimingRoot_.valid();
    const bool filteredAvailable = overviewAvailable && showingFilteredOverview();
    if (flowDisplayed_ && !isolatedFlow_)
        menu = exportMenu_;
    else if (treeAvailable)
        menu = treeExportMenu_;
    else if (timingAvailable || filteredAvailable)
        menu = overviewExportMenu_;
    export_->setMenu(menu);
    export_->setPopupMode(menu ? QToolButton::MenuButtonPopup : QToolButton::DelayedPopup);
    export_->setToolTip(timingAvailable ? tr("Export timing review for this clock family")
        : filteredAvailable ? tr("Export the filtered clock family overview")
        : overviewAvailable ? tr("Export the project clock family overview")
                            : tr("Export a clock diagram or open the other export options"));
    exportFamily_->setEnabled(exportAllowed_ && !cards_.empty());
    exportContext_->setEnabled(exportAllowed_ && treeAvailable && focusedClock_.valid());
    exportOverview_->setEnabled(exportAllowed_ && (treeAvailable || overviewAvailable));
    exportFlowSelection_->setEnabled(exportAllowed_ && flowDisplayed_ && viewedFlow_ && flowRow(*viewedFlow_));
    export_->setEnabled(exportAllowed_ && (treeAvailable || overviewAvailable || flowDisplayed_));
}

void ClockTopology::chooseSvgDestination(SvgScope scope) {
    auto title = tr("Export clock diagram");
    if (scope == SvgScope::FamilyOverview)
        title = tr("Export clock family overview");
    else if (scope == SvgScope::FilteredFamilyOverview)
        title = tr("Export filtered clock family overview");
    else if (scope == SvgScope::FamilyTimingReview)
        title = tr("Export clock family timing review");
    SvgExport job;
    if (const auto error = prepareSvgExport(scope, job); !error.isEmpty()) {
        QMessageBox::warning(this, title, error);
        return;
    }
    auto name = QStringLiteral("clock-family.svg");
    if (scope == SvgScope::ClockContext)
        name = QStringLiteral("clock-context.svg");
    else if (scope == SvgScope::FlowSelection)
        name = QStringLiteral("cdc-direction.svg");
    else if (scope == SvgScope::FamilyOverview)
        name = QStringLiteral("clock-families.svg");
    else if (scope == SvgScope::FilteredFamilyOverview)
        name = QStringLiteral("clock-families-filtered.svg");
    else if (scope == SvgScope::FamilyTimingReview)
        name = QStringLiteral("clock-family-timing-review.svg");
    else if (flowDisplayed_)
        name = QStringLiteral("cdc-flows.svg");
    const auto file = QFileDialog::getSaveFileName(this, title, name, tr("SVG drawings (*.svg)"));
    if (file.isEmpty())
        return;
    // Navigation can continue against the snapshot, but a different project can have different protected inputs.
    if (!exportAllowed_ || result_ != job.result || activeProject_.entry != job.project.entry ||
        activeProject_.target != job.project.target ||
        activeProject_.configurationInputs != job.project.configurationInputs) {
        QMessageBox::warning(this, title, tr("The analysis or project changed. Export the diagram again."));
        return;
    }
    emit exportPrepared(file, [file, job = std::move(job)] { return job.write(file); });
}

QString ClockTopology::startFlowReport(const QString& file) {
    if (file.isEmpty())
        return tr("Choose a destination before exporting CDC flows.");
    if (!exportAllowed_ || !flowDisplayed_ || isolatedFlow_)
        return tr("The CDC flows are unavailable for export.");
    const auto destination = fromUtf8(file.toStdString());
    if (const auto error = engine::reportPathError(*result_, activeProject_, {destination}))
        return str(*error);

    const auto root = selectedFlowRoot();
    auto rows = std::make_shared<const std::vector<FlowRow>>(flowRows(matchedFlows_, root));
    emit exportPrepared(file, [file, destination, result = result_, project = activeProject_,
                               diagram = flowDiagram(root), rows = std::move(rows)] {
        if (const auto error = engine::reportPathError(*result, project, {destination}))
            return str(*error);
        const auto gaps = coverageGaps(result.get());
        const auto origin = analysisOrigin(*result);
        return writeReportStream(file, [&](std::ostream& out) {
            const auto directions = std::span(*rows);
            std::map<ClockFlowKey, std::size_t> positions;
            for (std::size_t i = 0; i < directions.size(); ++i) {
                const auto& key = directions[i].key;
                if (key.launch.valid() && key.capture.valid() && key.launch != key.capture)
                    positions.emplace(key, i);
            }
            const auto write = [&](const QByteArray& bytes) {
                out.write(bytes.constData(), static_cast<std::streamsize>(bytes.size()));
            };
            const auto text = [&](const QString& value) { write(value.toHtmlEscaped().toUtf8()); };
            struct ClockTemplate { QByteArray svg; double height; };
            std::vector<ClockTemplate> clockTemplates;
            std::map<QString, std::size_t> clockTemplateIds;
            const auto clockTemplate = [&](const QString& clock, const QStringList& label) {
                auto [entry, inserted] = clockTemplateIds.try_emplace(clock, 0);
                if (inserted) {
                    SvgClockNames names(kFlowWidth);
                    names.add(clock, label);
                    if (const auto height = names.height(); height > 0) {
                        DiagramSvg fragment;
                        names.drawEntries(fragment, {});
                        clockTemplates.push_back({fragment.finish(), height - SvgClockNames::headingHeight()});
                        entry->second = clockTemplates.size();
                    }
                }
                return entry->second;
            };
            out << "<!doctype html>\n<html><head><meta charset=\"utf-8\">"
                   "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><title>";
            text(diagram.title);
            out << R"HTML(</title><style>
body{margin:0;background:#edf2f7;color:#1d2d45;font:15px system-ui,sans-serif}
main{max-width:58rem;margin:auto;padding:24px}
header,section{background:white;border:1px solid #d9e3ee;border-radius:12px;margin:0 0 20px;padding:16px}
.report-origin{padding:12px 16px;background:white;border:1px solid #d9e3ee;border-radius:8px;overflow-wrap:anywhere}
h1{font-size:25px;margin:0 0 8px}p{margin:0 0 8px}a{color:#225f8f}
.project-coverage-summary{padding:12px;background:#fff2cc;color:#593900;border-radius:7px;margin:12px 0}
.project-coverage-summary strong{display:block;margin-bottom:5px}
details{margin-top:12px}summary{cursor:pointer}details ol{columns:4;column-width:9em}
#direction-search-controls{display:flex;flex-wrap:wrap;gap:8px 12px;margin:10px 0}
#direction-search-controls[hidden]{display:none}
#direction-search-field{flex:0 1 26rem;min-width:0}
#direction-search-controls label{display:block;margin-bottom:4px}
#direction-search,#direction-verdict{box-sizing:border-box;max-width:100%;padding:7px;font:inherit;color:inherit;background:white;border:1px solid #879bb0;border-radius:6px}
#direction-search{width:100%}
#direction-count{color:#4c5e76}
#direction-list{list-style:none;margin:8px 0 0;padding:0 6px 0 0;max-height:12rem;overflow:auto}
#direction-list li{display:grid;align-items:center;grid-template-columns:minmax(0,1fr) auto auto;gap:12px;padding:5px 0;border-bottom:1px solid #d9e3ee}
#direction-list li[hidden]{display:none}
#direction-list a{overflow-wrap:anywhere}
#direction-list span{color:#4c5e76}
.direction-actions{display:flex;gap:6px;flex-wrap:wrap}
button,#save-comparison{justify-self:start;cursor:pointer;font:inherit;color:#225f8f;border:1px solid #879bb0;border-radius:5px;background:#f7f9fc;padding:4px 8px}
section nav{position:sticky;top:0;z-index:1;display:flex;align-items:center;gap:1em;flex-wrap:wrap;margin-bottom:12px;padding:4px 0;background:white}
#direction-comparison h2{font-size:20px;margin:0}
#direction-comparison nav{align-items:center;justify-content:space-between}
.comparison-actions{display:flex;gap:8px;flex-wrap:wrap}
#save-comparison{text-decoration:none}
svg{display:block;width:100%;height:auto}
.flow-viewport{overflow-x:auto;overflow-anchor:none}
.flow-viewport:focus-visible{outline:2px solid #225f8f;outline-offset:2px}
.flow-actual-size .flow-viewport>svg{width:var(--flow-width);max-width:none!important}
.flow-size[aria-pressed=true]{background:#edf5fc;border-color:#225f8f}
svg g:target > .flow-target{stroke:#225f8f;stroke-width:3}
@media(max-width:35rem){#direction-list li{grid-template-columns:1fr;gap:2px}}
@media print{body,section{background:white}main{padding:0;max-width:none}
header,section nav,#direction-comparison{display:none}section{padding:0;margin:0;border:0;break-inside:avoid;break-after:page}
section:last-child{break-after:auto}.flow-viewport{overflow:visible}
.flow-viewport>svg,.flow-actual-size .flow-viewport>svg{width:100%;max-width:100%!important;max-height:235mm!important}}
</style></head><body><main style="--flow-width:)HTML";
            text(coordinate(kFlowWidth));
            out << "px\"><p id=\"analysis-origin\" class=\"report-origin\">";
            text(origin);
            out << "</p><header id=\"index\"><h1>";
            text(diagram.title);
            out << "</h1><p>";
            text(tr("%1 directions · %2").arg(directions.size()).arg(diagram.totals.text(diagram.status)));
            out << "</p>\n";
            if (!diagram.filters.isEmpty()) {
                out << "<p>";
                text(diagram.filters);
                out << "</p>\n";
            }
            if (!gaps.isEmpty()) {
                out << "<aside class=\"project-coverage-summary\"><strong>";
                text(tr("Incomplete analysis coverage · Project-wide counts"));
                out << "</strong><p>";
                text(gaps.join(QStringLiteral(" · ")));
                out << "</p>";
                text(tr("Only analyzed connections are shown. Review unchecked scope in the project report."));
                out << "</aside>";
            }
            const auto pages = 1 + (directions.size() - 1) / kFlowsPerPage;
            out << "<details><summary>";
            text(tr("Page index (%1 pages)").arg(pages));
            out << "</summary><ol>\n";
            for (std::size_t page = 1; page <= pages; ++page) {
                out << "<li><a href=\"#page-" << page << "\">";
                text(tr("Page %1").arg(page));
                out << "</a></li>\n";
            }
            out << "</ol></details>\n<details id=\"direction-index\" open><summary>";
            text(tr("Direction index (%1)").arg(directions.size()));
            out << "</summary><div id=\"direction-search-controls\" hidden><div id=\"direction-search-field\">"
                   "<label for=\"direction-search\">";
            text(tr("Find by clock name"));
            out << "</label><input id=\"direction-search\" type=\"search\" spellcheck=\"false\"></div>\n";
            if (diagram.totals.violations && diagram.totals.review) {
                out << "<div><label for=\"direction-verdict\">";
                text(tr("Findings"));
                out << "</label><select id=\"direction-verdict\"><option value=\"\">";
                text(tr("All directions"));
                out << "</option><option value=\"violation\">";
                text(tr("With violations"));
                out << "</option><option value=\"review\">";
                text(tr("With review findings"));
                out << "</option></select></div>\n";
            }
            out << "</div><div role=\"status\"><p id=\"direction-count\" hidden data-label=\"";
            text(tr("Showing %1 of %2 directions"));
            out << "\"></p><p id=\"direction-no-match\" hidden>";
            text(tr("No directions match these filters."));
            out << "</p></div><ul id=\"direction-list\">\n";
            for (std::size_t i = 0; i < directions.size() && out; ++i) {
                const auto& direction = directions[i];
                const auto name = tr("%1 → %2").arg(direction.launch, direction.capture);
                const auto anchor = directionAnchor(i);
                const auto findings = direction.findings.matching(diagram.status);
                out << "<li";
                if (findings.violations)
                    out << " data-violation";
                if (findings.review)
                    out << " data-review";
                if (const auto launch = clockTemplate(direction.launch, direction.launchLabel))
                    out << " data-launch-name=\"" << launch << '"';
                if (const auto capture = clockTemplate(direction.capture, direction.captureLabel))
                    out << " data-capture-name=\"" << capture << '"';
                out << "><a href=\"#";
                text(anchor);
                out << "\">";
                text(name);
                out << "</a><span>";
                text(findings.text(diagram.status));
                out << "</span><div class=\"direction-actions\">";
                if (const auto reverse = positions.find(reverseFlowKey(direction.key));
                    reverse != positions.end() && reverse->second != i) {
                    out << "<button type=\"button\" hidden data-direction=\"";
                    text(anchor);
                    out << "\" data-reverse=\"";
                    text(directionAnchor(reverse->second));
                    out << "\" aria-label=\"";
                    text(tr("Compare both directions for %1").arg(name));
                    out << "\">";
                    text(tr("Compare"));
                    out << "</button>";
                }
                out << "<button type=\"button\" hidden data-direction=\"";
                text(anchor);
                out << "\" aria-label=\"";
                text(tr("Save SVG for %1").arg(name));
                out << "\">";
                text(tr("Save SVG"));
                out << "</button></div></li>\n";
            }
            out << "</ul></details></header>\n";
            const auto writeTemplate = [&](const QString& id, double height, const QByteArray& svg) {
                out << "<template id=\"";
                text(id);
                out << "\" data-height=\"";
                text(coordinate(height));
                out << "\">";
                write(svg);
                out << "</template>\n";
            };
            auto comparisonScope = diagram.title;
            if (!diagram.filters.isEmpty())
                comparisonScope += QStringLiteral(" · ") + diagram.filters;
            comparisonScope += QStringLiteral(" · ") + origin;
            const auto captionLines = wrapSvgText(comparisonScope, diagramFont(kDetailSize), kFlowTextWidth);
            const double extraCaption = kFlowMetadataPitch * static_cast<double>(captionLines.size() - 1);
            DiagramSvg caption;
            caption.wrappedText(captionLines, {kMargin, -10 - extraCaption}, kFlowMetadataPitch, kDetailSize,
                                kDetail, false, QStringLiteral("flow-export-caption"));
            writeTemplate(QStringLiteral("flow-svg-caption"), 62 + extraCaption, caption.finish());
            if (!clockTemplates.empty()) {
                DiagramSvg heading;
                SvgClockNames(kFlowWidth).drawHeading(heading, {}, tr("Full clock names"));
                writeTemplate(QStringLiteral("clock-names-heading"), SvgClockNames::headingHeight(), heading.finish());
                for (std::size_t i = 0; i < clockTemplates.size() && out; ++i) {
                    const auto& entry = clockTemplates[i];
                    writeTemplate(QStringLiteral("clock-name-%1").arg(i + 1), entry.height, entry.svg);
                }
            }
            const auto sizeToggle = [&](const QString& target) {
                out << "<button type=\"button\" class=\"flow-size\" aria-pressed=\"false\" aria-controls=\"";
                text(target);
                out << "\" hidden>";
                text(tr("Actual size"));
                out << "</button>";
            };
            out << "<section id=\"direction-comparison\" aria-labelledby=\"direction-comparison-title\" hidden "
                   "data-row-spacing=\"";
            text(coordinate(kFlowPitch));
            out << "\" data-svg-scope=\"";
            text(comparisonScope);
            out << "\" data-svg-direction-title=\"";
            text(tr("Selected CDC direction"));
            out << "\"><nav><h2 id=\"direction-comparison-title\">";
            text(tr("CDC direction comparison"));
            out << "</h2><div class=\"comparison-actions\">";
            sizeToggle(QStringLiteral("comparison-drawing"));
            out << "<a id=\"save-comparison\" download=\"cdc-direction-comparison.svg\">";
            text(tr("Save SVG"));
            out << "</a><button type=\"button\" id=\"close-comparison\">";
            text(tr("Back to direction index"));
            out << "</button></div></nav>";
            if (!diagram.filters.isEmpty()) {
                out << "<p>";
                text(diagram.filters);
                out << "</p>";
            }
            out << "<div id=\"comparison-drawing\" class=\"flow-viewport\" role=\"region\" "
                   "tabindex=\"0\" aria-labelledby=\"direction-comparison-title\"></div></section>\n";
            for (std::size_t page = 1; page <= pages && out; ++page) {
                const auto first = (page - 1) * kFlowsPerPage;
                const auto slice = directions.subspan(first, std::min(kFlowsPerPage, directions.size() - first));
                const auto drawingId = QStringLiteral("page-%1-diagram").arg(page);
                out << "<section id=\"page-" << page << "\"><nav><strong>";
                text(tr("Page %1 of %2").arg(page).arg(pages));
                out << "</strong><a href=\"#index\">";
                text(tr("Page index"));
                out << "</a><a href=\"#direction-index\">";
                text(tr("Direction index"));
                out << "</a>";
                if (page > 1) {
                    out << "<a href=\"#page-" << page - 1 << "\">";
                    text(tr("Previous page"));
                    out << "</a>";
                }
                if (page < pages) {
                    out << "<a href=\"#page-" << page + 1 << "\">";
                    text(tr("Next page"));
                    out << "</a>";
                }
                sizeToggle(drawingId);
                out << "</nav><div class=\"flow-viewport\" role=\"region\" tabindex=\"0\" id=\"";
                text(drawingId);
                out << "\" aria-label=\"";
                text(tr("CDC diagram on page %1").arg(page));
                out << "\">\n";
                write(withReportFooter(renderFlowPage(diagram, slice, first, directions.size(), nullptr,
                                                         FlowSvgMode::DirectionIndex), gaps));
                out << "\n</div></section>\n";
            }
            out << R"HTML(</main>
<script>
const search = document.getElementById('direction-search');
const verdict = document.getElementById('direction-verdict');
const list = document.getElementById('direction-list');
const count = document.getElementById('direction-count');
const noMatch = document.getElementById('direction-no-match');
const entries = Array.from(list.children, item => ({
  item,
  name: item.firstElementChild.textContent.toLocaleLowerCase()
}));
function filterDirections() {
  const query = search.value.trim().toLocaleLowerCase();
  const selected = verdict?.value;
  let visible = 0;
  for (const {item, name} of entries) {
    item.hidden = !name.includes(query) || Boolean(selected && !item.hasAttribute('data-' + selected));
    if (!item.hidden)
      visible++;
  }
  count.hidden = !visible || (!query && !selected);
  count.textContent = count.hidden ? '' : count.dataset.label.replace('%1', visible).replace('%2', entries.length);
  noMatch.hidden = visible > 0;
  list.scrollTop = 0;
  if (opener?.closest('li').hidden)
    closeComparison(false);
}

const comparison = document.getElementById('direction-comparison');
const drawing = document.getElementById('comparison-drawing');
const save = document.getElementById('save-comparison');
const back = document.getElementById('close-comparison');
const report = document.querySelector('main');
for (const button of list.querySelectorAll('button[data-direction]'))
  button.hidden = false;

let opener;
let downloadUrl;
function clearComparisonDownload() {
  if (!downloadUrl)
    return;
  URL.revokeObjectURL(downloadUrl);
  save.removeAttribute('href');
  downloadUrl = undefined;
}
function standaloneSvgUrl(board, heading) {
  const file = board.cloneNode(true);
  const scope = comparison.dataset.svgScope;
  const makeText = (tag, label, attributes = {}) => {
    const node = document.createElementNS(file.namespaceURI, tag);
    node.textContent = label;
    for (const [name, value] of Object.entries(attributes))
      node.setAttribute(name, value);
    return node;
  };
  const caption = document.getElementById('flow-svg-caption');
  const header = Number(caption.dataset.height);
  const {width, height} = board.viewBox.baseVal;
  file.setAttribute('viewBox', `0 ${-header} ${width} ${height + header}`);
  file.setAttribute('height', height + header);
  const backdrop = file.firstElementChild;
  backdrop.setAttribute('y', -header);
  backdrop.setAttribute('height', height + header);
  file.prepend(makeText('title', heading), makeText('desc', scope + '\n' + board.getAttribute('aria-label')));
  backdrop.after(
    makeText('text', heading, {x: 20, y: 33 - header, fill: '#1d2d45', 'font-family': 'Arial,sans-serif',
      'font-size': 22, 'font-weight': 700}),
    caption.content.firstElementChild.firstElementChild.cloneNode(true));
  const svg = new XMLSerializer().serializeToString(file);
  return URL.createObjectURL(new Blob([svg], {type: 'image/svg+xml;charset=utf-8'}));
}
function closeComparison(restoreFocus) {
  if (!opener)
    return;
  comparison.hidden = true;
  drawing.replaceChildren();
  clearComparisonDownload();
  if (restoreFocus)
    (opener.closest('li').hidden ? search : opener).focus();
  opener = undefined;
}
function directionDrawing(ids, entry) {
  const page = document.getElementById('page-1').querySelector('svg');
  const rows = ids.map(id => document.getElementById(id));
  const rowTop = row => Number(row.querySelector('.flow-target').getAttribute('y'));
  const top = rowTop(page.querySelector('g[id^="direction-"]'));
  const step = Number(comparison.dataset.rowSpacing);
  const {width} = page.viewBox.baseVal;
  const graphHeight = top + rows.length * step;
  const nameIds = [...new Set([entry.dataset.launchName, entry.dataset.captureName].filter(Boolean))];
  if (rows.length > 1)
    nameIds.sort((left, right) => Number(left) - Number(right));
  const names = nameIds.map(id => document.getElementById(`clock-name-${id}`));
  if (names.length)
    names.unshift(document.getElementById('clock-names-heading'));
  let height = graphHeight + names.reduce((sum, name) => sum + Number(name.dataset.height), 0);
  const board = page.cloneNode(false);
  board.setAttribute('viewBox', `0 0 ${width} ${height}`);
  board.setAttribute('height', height);
  board.setAttribute('role', 'img');
  board.setAttribute('aria-label', rows.map(row => row.querySelector('title').textContent.replace(/\n/g, '. ')).join(' / '));
  const backdrop = page.querySelector('rect').cloneNode(true);
  backdrop.setAttribute('y', 0);
  backdrop.setAttribute('height', height);
  board.append(backdrop);
  for (const heading of page.querySelectorAll('.flow-column-heading'))
    board.append(heading.cloneNode(true));
  rows.forEach((row, i) => {
    const copy = row.cloneNode(true);
    copy.removeAttribute('id');
    copy.querySelector('.flow-target').remove();
    copy.setAttribute('transform', `translate(0 ${top + i * step - rowTop(row)})`);
    board.append(copy);
  });
  if (names.length) {
    const fullNames = document.createElementNS(board.namespaceURI, 'g');
    fullNames.setAttribute('class', 'comparison-clock-names');
    let baseline = graphHeight;
    for (const name of names) {
      const part = document.createElementNS(board.namespaceURI, 'g');
      part.setAttribute('transform', `translate(0 ${baseline})`);
      for (const item of name.content.firstElementChild.children)
        part.append(item.cloneNode(true));
      fullNames.append(part);
      baseline += Number(name.dataset.height);
    }
    board.append(fullNames);
  }
  const coverage = page.querySelector('.project-coverage-notice');
  if (coverage) {
    const notice = coverage.cloneNode(true);
    notice.setAttribute('transform', `translate(0 ${height - Number(coverage.dataset.originY)})`);
    board.append(notice);
    height += Number(coverage.dataset.height);
    board.setAttribute('viewBox', `0 0 ${width} ${height}`);
    board.setAttribute('height', height);
    backdrop.setAttribute('height', height);
  }
  return board;
}
function compareDirections(button) {
  const board = directionDrawing([button.dataset.direction, button.dataset.reverse], button.closest('li'));
  drawing.replaceChildren(board);
  clearComparisonDownload();
  downloadUrl = standaloneSvgUrl(board, document.getElementById('direction-comparison-title').textContent);
  save.href = downloadUrl;
  opener = button;
  comparison.hidden = false;
  if (report.classList.contains('flow-actual-size'))
    centerFlowDrawing(drawing);
  comparison.scrollIntoView({block: 'start'});
  back.focus({preventScroll: true});
}
function saveDirection(button) {
  const board = directionDrawing([button.dataset.direction], button.closest('li'));
  const url = standaloneSvgUrl(board, comparison.dataset.svgDirectionTitle);
  const link = document.createElement('a');
  link.href = url;
  link.download = 'cdc-direction.svg';
  document.body.append(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
list.addEventListener('click', event => {
  const button = event.target.closest('button[data-direction]');
  if (button) {
    if (button.dataset.reverse)
      compareDirections(button);
    else
      saveDirection(button);
  } else if (event.target.closest('a')) {
    closeComparison(false);
  }
});
back.addEventListener('click', () => closeComparison(true));
comparison.addEventListener('keydown', event => {
  if (event.key === 'Escape') {
    event.preventDefault();
    closeComparison(true);
  }
});

function showDirection() {
  closeComparison(false);
  const target = document.getElementById(location.hash.slice(1));
  if (target && target.matches('svg g[id^="direction-"]'))
    target.scrollIntoView({block: 'center', inline: 'nearest'});
}
const sizeButtons = report.querySelectorAll('.flow-size');
function centerFlowDrawing(viewport) {
  viewport.scrollLeft = (viewport.scrollWidth - viewport.clientWidth) / 2;
}
function toggleFlowSize(event) {
  const viewport = document.getElementById(event.currentTarget.getAttribute('aria-controls'));
  const svg = viewport.querySelector('svg');
  const before = svg.getBoundingClientRect();
  // Keep the same part of the diagram in view as its height changes.
  const position = Math.max(0, Math.min(1, (innerHeight / 2 - before.top) / before.height));
  const actual = report.classList.toggle('flow-actual-size');
  for (const button of sizeButtons)
    button.setAttribute('aria-pressed', String(actual));
  if (actual)
    report.querySelectorAll('.flow-viewport').forEach(centerFlowDrawing);
  const after = svg.getBoundingClientRect();
  window.scrollBy(0, after.top - before.top + position * (after.height - before.height));
}
for (const button of sizeButtons) {
  button.hidden = false;
  button.addEventListener('click', toggleFlowSize);
}
window.addEventListener('hashchange', showDirection);
search.addEventListener('input', filterDirections);
verdict?.addEventListener('change', filterDirections);
document.getElementById('direction-search-controls').hidden = false;
filterDirections();
showDirection();
</script></body></html>
)HTML";
        }, FileWriteMode::ReplaceTarget);
    });
    return {};
}

QString ClockTopology::exportSvg(const QString& file, SvgScope scope) const {
    SvgExport job;
    const auto error = prepareSvgExport(scope, job);
    return error.isEmpty() ? job.write(file) : error;
}

QString ClockTopology::SvgExport::write(const QString& file) const {
    const auto bytes = withReportFooter(render(), coverageGaps(result.get()), analysisOrigin(*result));
    if (bytes.isEmpty())
        return tr("Could not render the clock diagram with coverage information.");
    if (const auto error = engine::reportPathError(*result, project, {fromUtf8(file.toStdString())}))
        return str(*error);
    return writeReportFile(file, {bytes.constData(), static_cast<std::size_t>(bytes.size())});
}

ClockTopology::FamilyOverview ClockTopology::projectFamilyOverview() const {
    FamilyOverview overview;
    overview.summary = tr("%1 families · %2 clocks · %3 clocks to verify")
        .arg(roots_.size()).arg(branches_.size()).arg(reviewClocks_.size());
    if (result_ && result_->cdc)
        overview.cdcNote = tr("A CDC path counts once in each family it touches.");

    std::vector<std::size_t> timingReview(branches_.size());
    for (const auto clock : reviewClocks_)
        ++timingReview[branches_[clock.index()].root.index()];
    std::vector<std::size_t> driverReview(branches_.size());
    for (const auto clock : unconfirmedDriverClocks_)
        ++driverReview[branches_[clock.index()].root.index()];
    if (!unconfirmedDriverClocks_.empty())
        overview.driverNote = tr("Driver review counts clocks with unconfirmed black-box drivers.");
    overview.rows.reserve(roots_.size());
    for (const auto root : roots_) {
        const auto& branch = branches_[root.index()];
        overview.rows.push_back({root, clockNames_[root.index()], branch.subtreeSize,
                                 timingReview[root.index()], branch.familyFindings, branch.familyBlackBoxSkips.count(),
                                 driverReview[root.index()], {}});
    }
    if (std::ranges::any_of(overview.rows, [](const auto& row) { return row.blackBoxSkips != 0; }))
        overview.blackBoxNote = tr("Black-box skips count unverified connections with a known capture or reference clock.");
    std::ranges::stable_sort(overview.rows, std::greater{}, [](const auto& family) {
        return std::tie(family.findings.violations, family.findings.review, family.blackBoxSkips,
                        family.driverReview, family.timingReview, family.clocks);
    });
    return overview;
}

ClockTopology::FamilyOverview ClockTopology::filteredFamilyOverview() const {
    auto overview = projectFamilyOverview();
    const auto total = overview.rows.size();
    std::vector<const QTreeWidgetItem*> visible(branches_.size());
    for (int row = 0; row < familyOverviewTable_->topLevelItemCount(); ++row) {
        const auto* item = familyOverviewTable_->topLevelItem(row);
        if (!item->isHidden())
            visible[item->data(0, kClockIdRole).toUInt()] = item;
    }
    std::erase_if(overview.rows, [&visible](const auto& row) { return !visible[row.root.index()]; });
    for (auto& row : overview.rows)
        row.matchingClock = visible[row.root.index()]->text(kOverviewMatchColumn);
    overview.summary = overview.rows.empty() ? tr("No matching clock families · %1 in project").arg(total)
                                              : tr("%1 of %2 clock families shown").arg(overview.rows.size()).arg(total);
    QStringList filters;
    const auto query = overviewSearch_->text().trimmed();
    if (!query.isEmpty())
        filters << tr("Search “%1”").arg(query);
    if (overviewStatus_->currentIndex() > 0)
        filters << tr("Status %1").arg(overviewStatus_->currentText());
    overview.filterNote = filters.join(QStringLiteral(" · "));
    return overview;
}

void ClockTopology::showFamilyOverview(clock::ClockId preferred) {
    const auto overview = projectFamilyOverview();
    auto summary = overview.summary.toHtmlEscaped();
    const bool hasCdc = !overview.cdcNote.isEmpty();
    const bool hasBlackBoxSkips = !overview.blackBoxNote.isEmpty();
    const bool hasDriverReview = !overview.driverNote.isEmpty();
    if (hasCdc)
        summary += QStringLiteral("<br>") + overview.cdcNote.toHtmlEscaped();
    if (hasBlackBoxSkips)
        summary += QStringLiteral("<br>") + overview.blackBoxNote.toHtmlEscaped();
    if (hasDriverReview)
        summary += QStringLiteral("<br>") + overview.driverNote.toHtmlEscaped();
    legend_->setText(summary);

    const QSignalBlocker block(familyOverviewTable_);
    const QSignalBlocker blockTiming(overviewTimingTable_);
    overviewTimingTable_->clear();
    familyOverviewTable_->clear();
    familyOverviewTable_->setColumnHidden(kOverviewViolationsColumn, !hasCdc);
    familyOverviewTable_->setColumnHidden(kOverviewReviewColumn, !hasCdc);
    familyOverviewTable_->setColumnHidden(kOverviewBlackBoxColumn, !hasBlackBoxSkips);
    familyOverviewTable_->setColumnHidden(kOverviewDriverColumn, !hasDriverReview);
    const auto currentFamily = preferred.valid() ? preferred : selectedFamily();
    const int rowHeight = familyOverviewTable_->fontMetrics().height() + 10;
    for (const auto& row : overview.rows) {
        auto* item = new QTreeWidgetItem({row.name, QString::number(row.clocks), QString::number(row.timingReview),
                                         QString::number(row.findings.violations), QString::number(row.findings.review),
                                         QString{}, QString::number(row.blackBoxSkips), QString::number(row.driverReview)});
        item->setData(0, kClockIdRole, row.root.value);
        item->setToolTip(0, row.name);
        item->setSizeHint(0, QSize(0, rowHeight));
        const auto emphasize = [item](int column, std::size_t count, const char* color, const char* background) {
            item->setData(column, kOverviewCountRole, QVariant::fromValue<qulonglong>(count));
            if (count) {
                item->setForeground(column, QColor(color));
                item->setBackground(column, QColor(background));
            }
        };
        emphasize(kOverviewTimingColumn, row.timingReview, kReview, kReviewFill);
        emphasize(kOverviewViolationsColumn, row.findings.violations, kViolation, kViolationFill);
        emphasize(kOverviewReviewColumn, row.findings.review, kReview, kReviewFill);
        emphasize(kOverviewBlackBoxColumn, row.blackBoxSkips, kReview, kReviewFill);
        emphasize(kOverviewDriverColumn, row.driverReview, kReview, kReviewFill);
        if (row.timingReview)
            item->setToolTip(kOverviewTimingColumn, tr("Open the clocks to verify in %1").arg(row.name));
        if (row.findings.violations)
            item->setToolTip(kOverviewViolationsColumn, tr("Open CDC violations for %1").arg(row.name));
        if (row.findings.review)
            item->setToolTip(kOverviewReviewColumn, tr("Open CDC review paths for %1").arg(row.name));
        if (row.blackBoxSkips)
            item->setToolTip(kOverviewBlackBoxColumn, tr("Open skipped black-box connections captured by %1").arg(row.name));
        if (row.driverReview)
            item->setToolTip(kOverviewDriverColumn, tr("Locate clocks with unconfirmed drivers in %1").arg(row.name));
        familyOverviewTable_->addTopLevelItem(item);
        if (row.root == currentFamily)
            familyOverviewTable_->setCurrentItem(item);
    }
    applyOverviewFilters();
    const auto columns = std::array{hasCdc, hasBlackBoxSkips, hasDriverReview};
    if (overviewColumns_ != columns && !overview.rows.empty()) {
        overviewColumns_ = columns;
        fitColumns(familyOverviewTable_);
        layout()->activate();
        familyOverviewPane_->layout()->activate();
        auto* header = familyOverviewTable_->header();
        int countColumnsWidth = 0;
        for (int column = 1; column < header->count(); ++column)
            if (column != kOverviewMatchColumn && !header->isSectionHidden(column))
                countColumnsWidth += header->sectionSizeHint(column);
        const int familyWidth = std::clamp(familyOverviewTable_->viewport()->width() - countColumnsWidth,
                                           header->minimumSectionSize(), 760);
        if (overviewFamilyWidthBeforeMatch_)
            overviewFamilyWidthBeforeMatch_ = familyWidth;
        else
            header->resizeSection(0, familyWidth);
    }
}

bool ClockTopology::showingFilteredOverview() const {
    return diagram_->currentIndex() == kFamilyOverview && !overviewTimingRoot_.valid() &&
           (!overviewSearch_->text().trimmed().isEmpty() || overviewStatus_->currentIndex() > 0);
}

void ClockTopology::applyOverviewFilters() {
    const auto query = overviewSearch_->text().trimmed();
    const auto column = overviewStatus_->currentData().toInt();
    const auto total = familyOverviewTable_->topLevelItemCount();
    struct Match {
        clock::ClockId clock;
        std::size_t count = 0;
        int priority = -1;
    };
    std::vector<Match> matchesByFamily;
    if (total && !query.isEmpty()) {
        matchesByFamily.resize(branches_.size());
        for (std::size_t index = 0; index < branches_.size(); ++index) {
            const auto& name = clockNames_[index];
            if (!name.contains(query, Qt::CaseInsensitive))
                continue;
            const auto root = branches_[index].root;
            auto& match = matchesByFamily[root.index()];
            ++match.count;
            // Prefer an exact name, then the root, then clock model order.
            const int priority = (name.compare(query, Qt::CaseInsensitive) == 0 ? 2 : 0) +
                                 (index == root.index() ? 1 : 0);
            if (priority > match.priority) {
                match.clock = clock::ClockId{static_cast<std::uint32_t>(index)};
                match.priority = priority;
            }
        }
    }
    const QSignalBlocker block(familyOverviewTable_);
    auto* selected = familyOverviewTable_->currentItem();
    QTreeWidgetItem* firstMatch = nullptr;
    int matches = 0;
    bool showMatchingClocks = false;
    for (int row = 0; row < total; ++row) {
        auto* item = familyOverviewTable_->topLevelItem(row);
        const auto family = clock::ClockId{item->data(0, kClockIdRole).toUInt()};
        const auto match = matchesByFamily.empty() ? Match{} : matchesByFamily[family.index()];
        const bool matchesStatus = column < 0 || item->data(column, kOverviewCountRole).toULongLong() != 0;
        const bool visible = matchesStatus && (query.isEmpty() || match.clock.valid());
        item->setHidden(!visible);
        QString matchLabel;
        if (visible && match.clock.valid() && (match.clock != family || match.count > 1)) {
            const auto& name = clockNames_[match.clock.index()];
            matchLabel = match.count > 1 ? tr("%1 (+%2)").arg(name).arg(match.count - 1) : name;
            showMatchingClocks = true;
        }
        item->setData(kOverviewMatchColumn, kClockIdRole, visible && match.clock.valid() ? QVariant(match.clock.value)
                                                                                      : QVariant{});
        item->setText(kOverviewMatchColumn, matchLabel);
        item->setToolTip(kOverviewMatchColumn, matchLabel.isEmpty() ? QString{}
                                                                  : QStringLiteral("<span>%1</span>").arg(matchLabel.toHtmlEscaped()));
        if (visible) {
            if (!firstMatch)
                firstMatch = item;
            ++matches;
        }
    }
    auto* header = familyOverviewTable_->header();
    if (showMatchingClocks && !overviewFamilyWidthBeforeMatch_) {
        overviewFamilyWidthBeforeMatch_ = header->sectionSize(0);
        familyOverviewTable_->setColumnHidden(kOverviewMatchColumn, false);
        header->setStretchLastSection(false);
        header->setSectionResizeMode(0, QHeaderView::Stretch);
    } else if (!showMatchingClocks && overviewFamilyWidthBeforeMatch_) {
        familyOverviewTable_->setColumnHidden(kOverviewMatchColumn, true);
        header->setSectionResizeMode(0, QHeaderView::Interactive);
        header->setStretchLastSection(true);
        header->resizeSection(0, *overviewFamilyWidthBeforeMatch_);
        overviewFamilyWidthBeforeMatch_.reset();
    }
    auto* next = selected && !selected->isHidden() ? selected : firstMatch;
    if (familyOverviewTable_->currentItem() != next)
        familyOverviewTable_->setCurrentItem(next);
    const bool filtered = !query.isEmpty() || column >= 0;
    overviewMatchCount_->setVisible(filtered);
    if (filtered)
        overviewMatchCount_->setText(matches ? tr("%1 of %2 families").arg(matches).arg(total)
                                              : tr("No matching clock families"));
    updateOverviewActions();
    updateExportButton();
}

ClockTopology::FamilyTimingReview ClockTopology::familyTimingReview() const {
    FamilyTimingReview review;
    for (const auto clock : reviewClocks_) {
        const auto& branch = branches_[clock.index()];
        if (branch.root == overviewTimingRoot_)
            review.rows.push_back({clock, clockNames_[clock.index()], timingReviewLabel(clock),
                                   branch.parent.valid() ? clockNames_[branch.parent.index()] : QString{}});
    }
    const auto& name = clockNames_[overviewTimingRoot_.index()];
    review.summary = review.rows.empty() ? tr("No clocks to verify in %1.").arg(name)
                                          : tr("%1 · Clocks to verify (%2)").arg(name).arg(review.rows.size());
    return review;
}

void ClockTopology::showOverviewTiming(clock::ClockId preferred) {
    const auto review = familyTimingReview();
    const QSignalBlocker block(overviewTimingTable_);
    overviewTimingTable_->clear();
    for (const auto& row : review.rows) {
        auto* item = new QTreeWidgetItem({row.name, row.reason, row.source});
        item->setData(0, kClockIdRole, row.id.value);
        item->setToolTip(0, QStringLiteral("<span>%1</span>").arg(row.name.toHtmlEscaped()));
        item->setToolTip(1, row.reason);
        if (!row.source.isEmpty())
            item->setToolTip(2, QStringLiteral("<span>%1</span>").arg(row.source.toHtmlEscaped()));
        overviewTimingTable_->addTopLevelItem(item);
        if (row.id == preferred)
            overviewTimingTable_->setCurrentItem(item);
    }
    if (!review.rows.empty() && !overviewTimingTable_->currentItem())
        overviewTimingTable_->setCurrentItem(overviewTimingTable_->topLevelItem(0));
    legend_->setText(QStringLiteral("<span>%1</span>").arg(review.summary.toHtmlEscaped()));
    updateOverviewActions();
}

clock::ClockId ClockTopology::selectedOverviewFamily() const {
    const auto* row = familyOverviewTable_->currentItem();
    return row && !row->isHidden() ? clock::ClockId{row->data(0, kClockIdRole).toUInt()} : clock::ClockId{};
}

clock::ClockId ClockTopology::selectedOverviewClock() const {
    const auto family = selectedOverviewFamily();
    if (!family.valid())
        return {};
    const auto match = familyOverviewTable_->currentItem()->data(kOverviewMatchColumn, kClockIdRole);
    return match.isValid() ? clock::ClockId{match.toUInt()} : family;
}

clock::ClockId ClockTopology::selectedOverviewTimingClock() const {
    const auto* row = overviewTimingTable_->currentItem();
    return row ? clock::ClockId{row->data(0, kClockIdRole).toUInt()} : clock::ClockId{};
}

qulonglong ClockTopology::overviewTimingCount() const {
    const auto* row = familyOverviewTable_->currentItem();
    return row && !row->isHidden() ? row->data(kOverviewTimingColumn, kOverviewCountRole).toULongLong() : 0;
}

void ClockTopology::openOverviewTiming() {
    if (diagram_->currentIndex() != kFamilyOverview || overviewTimingRoot_.valid() || !overviewTimingCount())
        return;
    overviewTimingRoot_ = selectedOverviewFamily();
    showOverviewTiming();
    updateExportButton();
    familyOverviewPane_->layout()->activate();
    const auto available = overviewTimingTable_->viewport()->width();
    fitColumns(overviewTimingTable_, std::max(240, available / 3));
    auto* header = overviewTimingTable_->header();
    header->resizeSection(0, std::max(header->sectionSize(0), std::min(180, available / 3)));
    header->resizeSection(1, std::max(header->sectionSize(1), std::min(220, available / 3)));
    overviewTimingTable_->setFocus(Qt::OtherFocusReason);
}

void ClockTopology::backToOverviewFamilies() {
    const auto preferred = overviewTimingRoot_;
    if (!preferred.valid())
        return;
    overviewTimingRoot_ = {};
    showFamilyOverview(preferred);
    familyOverviewTable_->scrollToItem(familyOverviewTable_->currentItem());
    familyOverviewTable_->setFocus(Qt::OtherFocusReason);
}

void ClockTopology::openOverviewClock(clock::ClockId clock) {
    if (diagram_->currentIndex() != kFamilyOverview || !clock.valid())
        return;
    const QSignalBlocker block(treeFilter_);
    treeFilter_->setCurrentIndex(0);
    locateClock(clock);
    canvas_->setFocus(Qt::OtherFocusReason);
}

void ClockTopology::openOverviewDriverReview() {
    const auto root = selectedOverviewFamily();
    if (diagram_->currentIndex() != kFamilyOverview || overviewTimingRoot_.valid() || !root.valid())
        return;
    std::vector<clock::ClockId> clocks;
    for (const auto id : unconfirmedDriverClocks_)
        if (branches_[id.index()].root == root)
            clocks.push_back(id);
    if (clocks.empty())
        return;
    if (clocks.size() == 1) {
        openOverviewClock(clocks.front());
        return;
    }

    const auto openedResult = result_;
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    for (const auto id : clocks) {
        auto name = clockNames_[id.index()];
        name.replace(u'&', QStringLiteral("&&"));
        auto* action = menu.addAction(name);
        action->setData(id.value);
        QStringList sources;
        for (const auto& source : openedResult->clocks->clock(id).ambiguousBlackBoxSources)
            sources << str(source.signalName).toHtmlEscaped();
        action->setToolTip(QStringLiteral("<span>%1</span>").arg(sources.join(QStringLiteral("<br>"))));
    }
    const auto* action = menu.exec(reviewOverviewDrivers_->mapToGlobal(reviewOverviewDrivers_->rect().bottomLeft()));
    if (action && result_ == openedResult)
        openOverviewClock(clock::ClockId{action->data().toUInt()});
}

void ClockTopology::updateOverviewActions() {
    const bool overview = diagram_->currentIndex() == kFamilyOverview;
    const bool timing = overview && overviewTimingRoot_.valid();
    const bool families = overview && !timing;
    overviewFilters_->setVisible(families);
    familyOverviewTable_->setVisible(families);
    overviewTimingTable_->setVisible(timing);
    openOverviewFamily_->setVisible(families);
    reviewOverviewTiming_->setVisible(families);
    backToOverviewFamilies_->setVisible(timing);
    locateOverviewTimingClock_->setVisible(timing);
    locateOverviewTimingClock_->setEnabled(timing && selectedOverviewTimingClock().valid());
    const auto count = families ? overviewTimingCount() : 0;
    reviewOverviewTiming_->setText(tr("Timing review (%1)").arg(count));
    reviewOverviewTiming_->setEnabled(count > 0);
    const auto root = selectedOverviewFamily();
    const auto* row = familyOverviewTable_->currentItem();
    reviewOverviewDrivers_->setVisible(families && root.valid() &&
                                       row->data(kOverviewDriverColumn, kOverviewCountRole).toULongLong() != 0);
    const bool visible = families && result_ && result_->cdc;
    const bool selected = root.valid() && root.index() < branches_.size();
    const auto clock = selectedOverviewClock();
    const bool openMatch = selected && clock != root;
    openOverviewFamily_->setText(openMatch ? tr("Open matching clock") : tr("Open family"));
    openOverviewFamily_->setToolTip(openMatch ? tr("Locate %1 in the clock tree").arg(clockNames_[clock.index()])
                                             : tr("Open the complete tree for the selected clock family"));
    openOverviewFamily_->setEnabled(selected);
    const auto findings = visible && selected ? branches_[root.index()].familyFindings : Findings{};
    updateFindingMenu(*reviewOverviewPaths_, *overviewReviewMenu_, *overviewViolations_, *overviewReview_, findings);
    reviewOverviewPaths_->setVisible(visible);
    reviewOverviewPaths_->setAccessibleName(tr("Review selected clock family's CDC paths (%1)").arg(findings.total()));
    reviewOverviewBlackBox_->setVisible(visible && selected && branches_[root.index()].familyBlackBoxSkips.count() != 0);
}

void ClockTopology::requestOverviewFindings(ClockFlowStatus status) {
    if (diagram_->currentIndex() == kFamilyOverview && !overviewTimingRoot_.valid())
        requestCdcFindings(selectedOverviewFamily(), true, status);
}

void ClockTopology::requestOverviewBlackBoxSkips() {
    if (diagram_->currentIndex() != kFamilyOverview || overviewTimingRoot_.valid())
        return;
    requestBlackBoxSkips({selectedOverviewFamily(), true});
}

void ClockTopology::requestBlackBoxSkips(BlackBoxClockScope scope) {
    if (const auto* rows = blackBoxSkips(scope); rows && rows->count())
        emit blackBoxSkipsRequested(scope, *rows);
}

const BlackBoxSkipRows* ClockTopology::blackBoxSkips(BlackBoxClockScope scope) const {
    if (!result_ || !result_->cdc || !scope.clock.valid() || scope.clock.index() >= branches_.size())
        return nullptr;
    const auto& branch = branches_[scope.clock.index()];
    if (!scope.family)
        return &branch.clockBlackBoxSkips;
    return branch.root == scope.clock ? &branch.familyBlackBoxSkips : nullptr;
}

QString ClockTopology::prepareSvgExport(SvgScope scope, SvgExport& job) const {
    const bool context = scope == SvgScope::ClockContext;
    const bool selection = scope == SvgScope::FlowSelection;
    const bool overview = scope == SvgScope::FamilyOverview;
    const bool filtered = scope == SvgScope::FilteredFamilyOverview;
    const bool timing = scope == SvgScope::FamilyTimingReview;
    if (context && !focusedClock_.valid())
        return tr("Select a clock in Clock Tree to export its direct connections.");
    const bool available = timing ? overviewTimingRoot_.valid()
                                  : filtered ? showingFilteredOverview() && !roots_.empty()
                                  : overview ? !roots_.empty() : context || !cards_.empty() || flowDisplayed_;
    if (!result_ || !exportAllowed_ || !available)
        return tr("The clock diagram is unavailable for export.");
    const auto selected = selection && flowDisplayed_ && viewedFlow_ ? flowRow(*viewedFlow_) : std::nullopt;
    if (selection && !selected)
        return tr("Select a direction in CDC Flows to export it.");
    job.result = result_;
    job.project = activeProject_;
    if (timing) {
        job.render = [data = familyTimingReview()] { return renderFamilyTimingReview(data); };
        return {};
    }
    if (overview || filtered) {
        job.render = [data = filtered ? filteredFamilyOverview() : projectFamilyOverview()] {
            return renderFamilyOverview(data);
        };
        return {};
    }
    if (flowDisplayed_) {
        const auto root = isolatedFlow_ ? clock::ClockId{} : selectedFlowRoot();
        auto diagram = flowDiagram(root);
        const auto page = pageFlows();
        auto rows = flowRows(selected ? page.subspan(*selected, 1) : page, root);
        auto first = flowPage_ * kFlowsPerPage;
        auto total = matchedFlows_.size();
        if (selected) {
            diagram.title = tr("Selected CDC direction");
            diagram.totals = rows.front().findings.matching(diagram.status);
            first = 0;
            total = 1;
        }
        job.render = [diagram = std::move(diagram), rows = std::move(rows), first, total] {
            return renderFlowPage(diagram, rows, first, total, nullptr);
        };
        return {};
    }

    auto tree = context ? focusedTree() : FocusedTree{};
    const std::span<const Card> cards = context ? tree.cards : cards_;
    const std::span<const Link> links = context ? tree.links : links_;
    const auto id = context ? focusedClock_ : cards_.front().id;
    const auto& branch = branches_[id.index()];
    const auto& findings = context ? branch.clockFindings : branch.familyFindings;
    TreeSvg data{
        .bounds = context ? tree.bounds : scene_->sceneRect(),
        .name = clockNames_[id.index()],
        .summary = context ? clockContextSummary() : familySummary_,
        .findings = result_->cdc && (context || showsFamilyCdcFindings(treeFilter()))
            ? std::optional{findings} : std::nullopt,
        .status = context ? ClockFlowStatus::All : treeCdcStatus(treeFilter()),
        .unknownPeriods = unknownPeriodCount(cards),
        .context = context,
        .cards = {},
        .links = {links.begin(), links.end()},
        .sourceChain = sourceChain(cards, focusedClock_),
        .columns = std::move(tree.columns),
    };
    data.cards.reserve(cards.size());
    for (const auto& card : cards) {
        const auto& evidence = branches_[card.id.index()];
        data.cards.push_back({card.bounds, card.name, card.kind, card.timing, card.tooltip,
                              clockNames_[card.id.index()], card.blackBoxLabel, card.blackBoxSourceLines,
                              card.ambiguousBlackBoxSignals, card.blackBoxSkips, card.findings, card.timingReview,
                              !evidence.parent.valid(), card.id == focusedClock_});
    }
    job.render = [tree = std::move(data)] { return renderTreeSvg(tree); };
    return {};
}

QByteArray ClockTopology::renderFamilyOverview(const FamilyOverview& overview) {
    const auto& families = overview.rows;
    const bool hasCdc = !overview.cdcNote.isEmpty();
    const bool hasBlackBoxSkips = !overview.blackBoxNote.isEmpty();
    const bool hasDriverReview = !overview.driverNote.isEmpty();
    const bool filtered = !overview.filterNote.isEmpty();
    const double driverWidth = hasDriverReview ? 135 : 0;
    const double width = (hasBlackBoxSkips ? 1045 : hasCdc ? 910 : 680) + driverWidth;
    const double nameX = kMargin + kInset;
    const double clocksX = hasCdc ? 470 : 465;
    const double timingX = hasCdc ? 555 : 550;
    const double driverX = timingX + 125;
    const double violationsX = 680 + driverWidth;
    const double reviewX = 800 + driverWidth;
    const double blackBoxX = 915 + driverWidth;
    constexpr double linePitch = 19;
    constexpr int nameSize = 16;
    const auto nameFont = diagramFont(nameSize, true);
    const auto filterLines = filtered ? wrapSvgText(overview.filterNote, diagramFont(kDetailSize), width - 2 * kMargin)
                                      : QStringList{};
    const double coverageNoteHeight = 21.0 * (static_cast<int>(hasBlackBoxSkips) + static_cast<int>(hasDriverReview));
    const double headingY = (hasCdc ? 110 : 89) + coverageNoteHeight + static_cast<double>(filterLines.size()) * linePitch;
    double nextRow = headingY + 10;
    struct Layout {
        QStringList name;
        QStringList matchingClock;
        QRectF bounds;
    };
    std::vector<Layout> layout;
    layout.reserve(families.size());
    for (const auto& family : families) {
        auto name = wrapSvgText(family.name, nameFont, clocksX - nameX - 14);
        auto matchingClock = family.matchingClock.isEmpty() ? QStringList{}
            : wrapSvgText(tr("Matching clock: %1").arg(family.matchingClock), diagramFont(kDetailSize), clocksX - nameX - 14);
        const double rowHeight = 26 + static_cast<double>(name.size() + matchingClock.size()) * linePitch;
        layout.push_back({std::move(name), std::move(matchingClock), {kMargin, nextRow, width - 2 * kMargin, rowHeight}});
        nextRow += rowHeight + 6;
    }

    const auto title = filtered ? tr("Filtered clock family overview") : tr("Clock family overview");
    auto description = hasCdc ? overview.summary + QStringLiteral(". ") + overview.cdcNote : overview.summary;
    if (hasBlackBoxSkips)
        description += QStringLiteral(" ") + overview.blackBoxNote;
    if (hasDriverReview)
        description += QStringLiteral(" ") + overview.driverNote;
    if (filtered)
        description += QStringLiteral(" · ") + overview.filterNote;
    DiagramSvg svg({0, 0, width, nextRow + kMargin - 6}, title, description);
    svg.text(title, {kMargin, 38}, 23, kInk, true);
    svg.text(overview.summary, {kMargin, 60}, kDetailSize, kDetail, false,
             filtered ? QStringLiteral("filtered-clock-family-summary") : QString{});
    if (hasCdc)
        svg.text(overview.cdcNote, {kMargin, 81}, kDetailSize, kDetail);
    if (hasBlackBoxSkips)
        svg.text(overview.blackBoxNote, {kMargin, 102}, kDetailSize, kDetail);
    if (hasDriverReview)
        svg.text(overview.driverNote, {kMargin, (hasCdc ? 102.0 : 81.0) + (hasBlackBoxSkips ? 21 : 0)}, kDetailSize, kDetail);
    if (filtered)
        svg.wrappedText(filterLines, {kMargin, (hasCdc ? 102.0 : 81.0) + coverageNoteHeight}, linePitch, kDetailSize, kDetail, false,
                        QStringLiteral("filtered-clock-family-criteria"));
    if (filtered && families.empty())
        return svg.finish();
    svg.text(tr("Clock family"), {nameX, headingY}, kDetailSize, kDetail, true);
    svg.text(tr("Clocks"), {clocksX, headingY}, kDetailSize, kDetail, true);
    svg.text(tr("Clocks to verify"), {timingX, headingY}, kDetailSize, kDetail, true);
    if (hasDriverReview)
        svg.text(tr("Driver review"), {driverX, headingY}, kDetailSize, kDetail, true);
    if (hasCdc) {
        svg.text(tr("CDC violations"), {violationsX, headingY}, kDetailSize, kDetail, true);
        svg.text(tr("CDC review"), {reviewX, headingY}, kDetailSize, kDetail, true);
    }
    if (hasBlackBoxSkips)
        svg.text(tr("Black-box skips"), {blackBoxX, headingY}, kDetailSize, kDetail, true);

    for (std::size_t i = 0; i < families.size(); ++i) {
        const auto& family = families[i];
        const auto& row = layout[i];
        auto rowTitle = tr("%1 · %2 clocks · Clocks to verify %3").arg(family.name).arg(family.clocks).arg(family.timingReview);
        if (hasCdc)
            rowTitle += QStringLiteral(" · ") + family.findings.text();
        if (hasBlackBoxSkips)
            rowTitle += tr(" · Black-box skips %1").arg(family.blackBoxSkips);
        if (hasDriverReview)
            rowTitle += tr(" · Driver review %1").arg(family.driverReview);
        svg.startGroup(rowTitle);
        svg.rect(row.bounds, QString::fromLatin1(kDerivedFill), QStringLiteral("none"));
        const double baseline = row.bounds.top() + 27;
        svg.wrappedText(row.name, {nameX, baseline}, linePitch, nameSize, kInk, true,
                        QStringLiteral("clock-family-overview-name"));
        if (!row.matchingClock.isEmpty())
            svg.wrappedText(row.matchingClock, {nameX, baseline + static_cast<double>(row.name.size()) * linePitch},
                            linePitch, kDetailSize, kKnown, false, QStringLiteral("clock-family-overview-match"));
        svg.text(QString::number(family.clocks), {clocksX, baseline}, 18, kInk, true,
                 QStringLiteral("clock-family-overview-clocks"));
        svg.text(QString::number(family.timingReview), {timingX, baseline}, 18, family.timingReview ? kReview : kDetail,
                 true, QStringLiteral("clock-family-overview-timing"));
        if (hasDriverReview)
            svg.text(QString::number(family.driverReview), {driverX, baseline}, 18, family.driverReview ? kReview : kDetail,
                     true, QStringLiteral("clock-family-overview-drivers"));
        if (hasCdc) {
            const auto count = [&](std::size_t value, double x, ClockFlowStatus status, const QString& cssClass) {
                svg.text(QString::number(value), {x, baseline}, 18, family.findings.color(status), true, cssClass);
            };
            count(family.findings.violations, violationsX, ClockFlowStatus::Violations,
                  QStringLiteral("clock-family-overview-violations"));
            count(family.findings.review, reviewX, ClockFlowStatus::Review, QStringLiteral("clock-family-overview-review"));
        }
        if (hasBlackBoxSkips)
            svg.text(QString::number(family.blackBoxSkips), {blackBoxX, baseline}, 18,
                     family.blackBoxSkips ? kReview : kDetail, true, QStringLiteral("clock-family-overview-black-box-skips"));
        svg.endGroup();
    }
    return svg.finish();
}

QByteArray ClockTopology::renderFamilyTimingReview(const FamilyTimingReview& review) {
    constexpr double width = 960;
    constexpr double nameX = kMargin + kInset;
    constexpr double reasonX = 376;
    constexpr double sourceX = 648;
    constexpr double pitch = 20;
    constexpr int textSize = 15;
    const auto textFont = diagramFont(textSize);
    const auto nameFont = diagramFont(textSize, true);
    const auto summary = wrapSvgText(review.summary, textFont, width - 2 * kMargin);
    const double headingY = 68 + static_cast<double>(summary.size()) * pitch;
    double nextRow = headingY + 12;
    struct RowLayout {
        QStringList name, reason, source;
        QRectF bounds;
    };
    std::vector<RowLayout> rows;
    rows.reserve(review.rows.size());
    for (const auto& item : review.rows) {
        auto name = wrapSvgText(item.name, nameFont, reasonX - nameX - kInset);
        auto reason = wrapSvgText(item.reason, textFont, sourceX - reasonX - kInset);
        auto source = wrapSvgText(item.source.isEmpty() ? QStringLiteral("—") : item.source, textFont,
                                  width - kMargin - sourceX - kInset);
        const double height = 18 + static_cast<double>(std::max({name.size(), reason.size(), source.size()})) * pitch;
        rows.push_back({std::move(name), std::move(reason), std::move(source),
                        {kMargin, nextRow, width - 2 * kMargin, height}});
        nextRow += height + 6;
    }

    const auto title = tr("Clock family timing review");
    const double height = rows.empty() ? headingY + 8 : nextRow + kMargin - 6;
    DiagramSvg svg({0, 0, width, height}, title, review.summary);
    svg.text(title, {kMargin, 38}, 23, kInk, true);
    svg.wrappedText(summary, {kMargin, 64}, pitch, textSize, kDetail, false,
                    QStringLiteral("clock-family-timing-summary"));
    if (!rows.empty()) {
        svg.text(tr("Clock"), {nameX, headingY}, kDetailSize, kDetail, true);
        svg.text(tr("Timing reason"), {reasonX, headingY}, kDetailSize, kDetail, true);
        svg.text(tr("Direct source"), {sourceX, headingY}, kDetailSize, kDetail, true);
    }
    for (const auto& row : rows) {
        svg.rect(row.bounds, QString::fromLatin1(kDerivedFill), QStringLiteral("none"));
        const double y = row.bounds.top() + 22;
        svg.wrappedText(row.name, {nameX, y}, pitch, textSize, kInk, true,
                        QStringLiteral("clock-family-timing-name"));
        svg.wrappedText(row.reason, {reasonX, y}, pitch, textSize, kReview, false,
                        QStringLiteral("clock-family-timing-reason"));
        svg.wrappedText(row.source, {sourceX, y}, pitch, textSize, kDetail, false,
                        QStringLiteral("clock-family-timing-source"));
    }
    return svg.finish();
}

QByteArray ClockTopology::renderTreeSvg(const TreeSvg& tree) {
    auto bounds = tree.bounds;
    const auto& name = tree.name;
    auto summary = tree.summary;
    const auto status = tree.status;
    const auto context = tree.context;
    const auto cdcSummary = !tree.findings ? QString{}
        : context ? tr("Selected clock · %1").arg(tree.findings->text()) : tree.findings->text(status);
    if (context && tree.findings)
        summary += tr(" · CDC counts for selected clock");

    std::vector<const TreeSvgCard*> timingCards;
    std::map<QString, std::size_t> reasons;
    std::size_t unconfirmed = 0;
    for (const auto& card : tree.cards) {
        unconfirmed += !card.ambiguousBlackBoxSignals.isEmpty();
        if (!card.timingReview.isEmpty()) {
            timingCards.push_back(&card);
            ++reasons[card.timingReview];
        }
    }
    const auto timingLabel = (unconfirmed || tree.unknownPeriods) ? tr("Timing to verify") : tr("Clocks to verify");
    if (unconfirmed)
        summary += tr(" · Clocks with unconfirmed drivers %1").arg(unconfirmed);
    std::stable_partition(timingCards.begin(), timingCards.end(), [](const auto* card) { return card->selected; });
    QStringList reasonCounts;
    for (const auto& [reason, count] : reasons)
        reasonCounts << tr("%1 × %2").arg(count).arg(reason);

    const double columnHeader = context ? kContextHeader : 0;
    const int metricColumns = tree.unknownPeriods ? 4 : 3;
    bounds.setWidth(std::max(bounds.width(), tree.unknownPeriods ? 700.0 : 530.0));
    constexpr int titleSize = 22;
    constexpr double titlePitch = 27;
    const auto titleFont = diagramFont(titleSize, true);
    const double titleWidth = bounds.width() - 2 * kMargin;
    const auto titleLines = QFontMetricsF(titleFont).horizontalAdvance(name) <= titleWidth
        ? QStringList{name} : wrapSvgText(name, titleFont, titleWidth - 4);
    const double extraTitle = static_cast<double>(titleLines.size() - 1) * titlePitch;
    constexpr double detailPitch = 18;
    const auto detailFont = diagramFont(kDetailSize);
    const auto summaryLines = wrapSvgText(summary, detailFont, titleWidth - 4);
    const std::size_t indexColumns = !context && bounds.width() >= kTreeNameTwoColumnWidth ? 2 : 1;
    SvgClockNames moreTimingClocks(bounds.width(), indexColumns);
    std::set<const TreeSvgCard*> clockNamesInTimingFooter;
    std::vector<QStringList> timingPreview;
    constexpr qsizetype timingPreviewLimit = 5;
    qsizetype timingPreviewLines = 0;
    for (const auto* card : timingCards) {
        auto lines = wrapSvgText(tr("%1 — %2").arg(card->fullName, card->timingReview), detailFont, titleWidth - 4);
        if (timingPreviewLines + lines.size() <= timingPreviewLimit) {
            timingPreviewLines += lines.size();
            timingPreview.push_back(std::move(lines));
        } else {
            const auto shortName = SvgClockNames::shortenedLabel(card->fullName, card->name);
            const auto heading = shortName.isEmpty() ? card->timingReview : tr("%1 — %2").arg(shortName, card->timingReview);
            moreTimingClocks.addEntry(card->fullName, heading);
            clockNamesInTimingFooter.insert(card);
        }
    }
    const auto remainingTimingClocks = timingCards.size() - timingPreview.size();
    const auto reasonLines = remainingTimingClocks == 0 ? QStringList{}
        : wrapSvgText(reasonCounts.join(QStringLiteral(" · ")), detailFont, titleWidth - 4);
    const double metricsTop = 72 + static_cast<double>(summaryLines.size() - 1) * detailPitch;
    constexpr double metricHeight = 54;
    const double reasonsBaseline = metricsTop + metricHeight + 16;
    const auto timingLines = reasonLines.size() + timingPreviewLines + (remainingTimingClocks ? 1 : 0);
    const double legendBaseline = reasonsBaseline + static_cast<double>(timingLines) * detailPitch;
    SvgClockNames fullNames(bounds.width(), indexColumns);
    for (const auto& card : tree.cards)
        if (card.fullName != name && !clockNamesInTimingFooter.contains(&card))
            fullNames.add(card.fullName, card.name);
    SvgClockNames blackBoxSourceLines(bounds.width(), indexColumns);
    SvgClockNames ambiguousBlackBoxSignals(bounds.width(), indexColumns);
    for (const auto& card : tree.cards) {
        const auto heading = card.name.join(QLatin1Char(' '));
        for (const auto& source : card.blackBoxSourceLines)
            blackBoxSourceLines.addEntry(source, card.fullName);
        if (!card.ambiguousBlackBoxSignals.isEmpty()) {
            const auto signalNames = card.ambiguousBlackBoxSignals.join(QStringLiteral(" · "));
            ambiguousBlackBoxSignals.addEntry(signalNames, signalNames == card.fullName ? QString{} : heading);
        }
    }
    const double nameNoteHeight = !context && fullNames.height() > 0 ? kTreeNameNoteHeight : 0;
    const auto graphBottom = bounds.bottomLeft();
    const double dividerY = legendBaseline + 16 + nameNoteHeight;
    bounds.setTop(bounds.top() - dividerY - 5 - columnHeader - extraTitle);
    bounds.setBottom(bounds.bottom() + moreTimingClocks.height() + fullNames.height() + blackBoxSourceLines.height() +
                     ambiguousBlackBoxSignals.height());
    auto description = tr("%1. %2 %3").arg(summary, timingLabel).arg(timingCards.size());
    description += unknownPeriodNote(tree.unknownPeriods);
    if (!reasonCounts.isEmpty())
        description += QStringLiteral(". ") + reasonCounts.join(QStringLiteral(" · "));
    if (!cdcSummary.isEmpty())
        description += QStringLiteral(". ") + cdcSummary;
    if (!tree.sourceChain.empty())
        description += tr(". The blue highlight follows the selected clock's sources");
    DiagramSvg svg(bounds, context ? tr("Clock context for %1").arg(name) : tr("Clock family %1").arg(name),
                   tr("%1. Arrows point from clock source to derived clock. "
                      "Dashed arrows mark timing to verify.").arg(description));
    const auto origin = bounds.topLeft() + QPointF(kMargin, 0);
    const auto titleBaseline = origin + QPointF(0, 37);
    if (titleLines.size() > 1)
        svg.wrappedText(titleLines, titleBaseline, titlePitch, titleSize, kInk, true, QStringLiteral("clock-tree-title"));
    else
        svg.text(name, titleBaseline, titleSize, kInk, true);
    const auto summaryOrigin = origin + QPointF(0, extraTitle);
    svg.wrappedText(summaryLines, summaryOrigin + QPointF(0, 59), detailPitch, kDetailSize, kDetail, false,
                    QStringLiteral("clock-tree-summary"));

    constexpr double metricGap = 8;
    const double metricWidth = std::min(182.0, (titleWidth - (metricColumns - 1) * metricGap) / metricColumns);
    auto metricOrigin = summaryOrigin + QPointF(0, metricsTop);
    const auto metric = [&](const QString& label, std::size_t count, const char* emphasis, const char* tint,
                            const QString& cssClass) {
        const auto ink = count ? emphasis : kDetail;
        svg.rect({metricOrigin, QSizeF(metricWidth, metricHeight)}, QString::fromLatin1(count ? tint : kDerivedFill),
                 QString::fromLatin1(count ? "none" : kTrunk), 0.7);
        svg.text(label, metricOrigin + QPointF(10, 18), kDetailSize, ink, true);
        svg.text(QString::number(count), metricOrigin + QPointF(10, 43), 23, ink, true, cssClass);
        metricOrigin.rx() += metricWidth + metricGap;
    };
    metric(timingLabel, timingCards.size(), kReview, kReviewFill, QStringLiteral("clock-tree-timing-count"));
    if (tree.unknownPeriods)
        metric(tr("Unknown periods"), tree.unknownPeriods, kReview, kReviewFill,
               QStringLiteral("clock-tree-unknown-period-count"));
    if (tree.findings) {
        const auto& findings = *tree.findings;
        if (status != ClockFlowStatus::Review)
            metric(tr("CDC violations"), findings.violations, kViolation, kViolationFill,
                   QStringLiteral("clock-tree-violation-count"));
        if (status != ClockFlowStatus::Violations)
            metric(tr("CDC paths to review"), findings.review, kReview, kReviewFill,
                   QStringLiteral("clock-tree-review-count"));
    }
    auto timingBaseline = summaryOrigin + QPointF(0, reasonsBaseline);
    if (!reasonLines.isEmpty()) {
        svg.wrappedText(reasonLines, timingBaseline, detailPitch, kDetailSize, kReview, false,
                        QStringLiteral("clock-tree-timing-reasons"));
        timingBaseline.ry() += static_cast<double>(reasonLines.size()) * detailPitch;
    }
    for (const auto& entry : timingPreview) {
        svg.wrappedText(entry, timingBaseline, detailPitch, kDetailSize, kReview, false,
                        QStringLiteral("clock-tree-timing-clock"));
        timingBaseline.ry() += static_cast<double>(entry.size()) * detailPitch;
    }
    if (remainingTimingClocks)
        svg.text(tr("More clocks to verify below (%1)").arg(remainingTimingClocks), timingBaseline, kDetailSize, kReview,
                 true, QStringLiteral("clock-tree-timing-more"));
    const auto key = [&](double x, const QString& label, const char* color, bool dashed) {
        const auto p = summaryOrigin + QPointF(x, legendBaseline);
        svg.line({p, p + QPointF(24, 0)}, color, 2.1, dashed);
        svg.text(label, p + QPointF(31, 4), kDetailSize, color);
    };
    key(0, tr("Source link"), kEdge, false);
    key(136, tr("Timing to verify"), kReview, true);
    if (!tree.sourceChain.empty()) {
        const auto p = summaryOrigin + QPointF(288, legendBaseline);
        svg.highlightSourceChain({p, p + QPointF(24, 0)});
        key(288, tr("Selected source chain"), kEdge, false);
    }
    if (nameNoteHeight > 0)
        svg.text(tr("Full clock names below"), summaryOrigin + QPointF(0, legendBaseline + 22), kDetailSize, kKnown,
                 true, QStringLiteral("tree-name-index-note"));
    const auto divider = summaryOrigin + QPointF(0, dividerY);
    svg.line({divider, {bounds.right() - kMargin, divider.y()}}, kTrunk, 0.7);
    for (qsizetype i = 0; i < tree.columns.size(); ++i)
        svg.text(tree.columns[i], {static_cast<double>(i) * kColumn + kInset,
                                   tree.bounds.top() + kContextColumnBaseline},
                 kDetailSize, kDetail, true);

    for (const auto& route : tree.sourceChain)
        svg.highlightSourceChain(route, QStringLiteral("clock-tree-source-chain"));
    for (const auto& link : tree.links) {
        const auto color = link.color();
        svg.line(link.line, color, link.width(), link.kind == Link::Kind::Review);
        if (link.kind != Link::Kind::Trunk)
            svg.arrow(link.line.p2(), color);
    }

    for (const auto& card : tree.cards) {
        const bool review = !card.timingReview.isEmpty();
        const auto [stroke, fill] = cardColors(review, card.root);
        svg.startGroup(card.tooltip);
        svg.rect(card.bounds, fill, stroke, card.selected ? kFocusedOutline : kCardOutline);
        const auto inset = card.bounds.topLeft() + QPointF(kInset, 0);
        svg.text(card.kind, inset + QPointF(0, kKindBaseline), kKindSize, review ? kReview : kKnown, true,
                 review ? QStringLiteral("clock-timing-reason") : QString{});
        for (qsizetype i = 0; i < card.name.size(); ++i)
            svg.text(card.name[i], inset + QPointF(0, nameBaseline(card.name, i)), kNameSize, kInk, true);
        svg.text(card.timing, inset + QPointF(0, kTimingBaseline), kDetailSize, kDetail);
        const auto lastLine = card.bounds.height() - kBlackBoxLabelBottom;
        if (!card.blackBoxLabel.isEmpty()) {
            const bool ambiguous = !card.ambiguousBlackBoxSignals.isEmpty();
            svg.text(card.blackBoxLabel, inset + QPointF(0, lastLine - (card.blackBoxSkips ? kBlackBoxLabelHeight : 0)),
                     kDetailSize, ambiguous ? kReview : kKnown, false,
                     ambiguous ? QStringLiteral("clock-tree-black-box-unconfirmed") : QStringLiteral("clock-tree-black-box-label"));
        }
        if (card.blackBoxSkips)
            svg.text(tr("Black-box skips %1").arg(card.blackBoxSkips), inset + QPointF(0, lastLine),
                     kDetailSize, kDetail, true, QStringLiteral("clock-tree-black-box-skips"));
        for (const auto& badge : treeBadges(card.findings, card.bounds)) {
            svg.rect(badge.bounds, QString::fromLatin1(badge.fill), QStringLiteral("none"));
            svg.text(badge.text, badge.baseline, kFindingBadgeSize, badge.color, true);
        }
        svg.endGroup();
    }
    moreTimingClocks.draw(svg, graphBottom, tr("More clocks to verify"), QStringLiteral("clock-tree-timing-name"));
    fullNames.draw(svg, graphBottom + QPointF(0, moreTimingClocks.height()), tr("Full clock names"));
    blackBoxSourceLines.draw(svg, graphBottom + QPointF(0, moreTimingClocks.height() + fullNames.height()),
                           tr("Black-box clock sources"), QStringLiteral("clock-tree-black-box-instance"));
    ambiguousBlackBoxSignals.draw(svg, graphBottom + QPointF(0, moreTimingClocks.height() + fullNames.height() +
                                                              blackBoxSourceLines.height()),
                                  tr("Unconfirmed black-box clock sources"), QStringLiteral("clock-tree-black-box-signal"));
    return svg.finish();
}

} // namespace opencdc::gui
