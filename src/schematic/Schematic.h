#pragma once

// CDC schematic model (architecture §10, stage 6): a small graph of the
// registers, logic and synchronizer stages around one CDC path, with a
// layered layout. No Qt dependency: the GUI only draws the result.

#include "cdc/CdcModel.h"
#include "core/SourceLocation.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace opencdc::schematic {

enum class NodeKind : std::uint8_t { Register, Input, BlackBox, Latch, Memory, Logic, Dummy, Output, Reader };

/// What a node is in the CDC picture (bit set).
enum Role : std::uint32_t {
    kSource = 1u << 0,        ///< source of a crossing
    kDestination = 1u << 1,   ///< destination register of a crossing (first synchronizer stage)
    kSyncStage = 1u << 2,     ///< later synchronizer stage
    kQualifier = 1u << 3,     ///< synchronized signal that qualifies data (enable/select)
    kReconvergence = 1u << 4, ///< register where synchronized signals reconverge (CDC-005)
    kQualifierState = 1u << 6, ///< actual register between the synchronized tap and capture control
    kEquivalentControl = 1u << 5, ///< the same stage also has a proven data-equivalent synchronous control
};

struct Point {
    double x = 0;
    double y = 0;
};

struct Node {
    std::size_t id = 0;
    NodeKind kind = NodeKind::Register;
    std::string name;   ///< full hierarchical name (unique key)
    std::string label;  ///< short text drawn in the box
    std::string qualifiedLabel; ///< full dependency label when internal readers have ambiguous short names
    std::string clock;  ///< clock domain name ("" for logic)
    std::string detail; ///< tooltip text
    SourceLocation loc;
    std::uint32_t observedStages = 0; ///< output boundary, without assigning a receiver clock
    cdc::OutputConnection outputConnection = cdc::OutputConnection::Unknown;
    std::uint32_t roles = 0;
    cdc::AnalysisStatus status = cdc::AnalysisStatus::Safe; ///< worst status of the paths ending here
    std::vector<std::size_t> paths; ///< CDC paths this node belongs to

    // Layout (filled by layout())
    int layer = 0;
    int order = 0;
    double x = 0; ///< top-left
    double y = 0;
    double w = 0;
    double h = 0;
};

enum class EdgeKind : std::uint8_t {
    Path,          ///< along a CDC path, source to first synchronizer stage
    Chain,         ///< between synchronizer stages
    Qualifier,     ///< synchronized qualifier into the destination's enable/select
    Reconvergence, ///< synchronizer output to a reconvergence point (through registers)
    Output,        ///< observed synchronizer stage to the selected top-level output
    Reader,        ///< exact internal reset-stage dependency (may pass through logic)
};

struct Edge {
    std::size_t from = 0;
    std::size_t to = 0;
    EdgeKind kind = EdgeKind::Path;
    std::string label;              ///< net or pin name
    bool crossesClocks = false;     ///< the edge goes from one clock domain into another
    std::vector<std::size_t> paths; ///< CDC paths using this edge
    std::vector<Point> points;      ///< route, from `from` to `to` (filled by layout())
    std::string detail;             ///< additional dependency evidence for tooltips and SVG titles
    bool equivalentDataSample = false;
};

struct Schematic {
    std::string title;
    std::vector<std::size_t> paths; ///< CDC paths drawn
    std::size_t focusPath = 0;      ///< the path the schematic was built for
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    double width = 0;
    double height = 0;
    bool qualifierTraceIncomplete = false; ///< some qualifier dependencies were omitted by presentation bounds
    bool truncated = false; ///< more related paths exist than were drawn

    [[nodiscard]] const Node* find(std::string_view name) const;
};

[[nodiscard]] std::string_view pathStatusLabel(cdc::AnalysisStatus status);
[[nodiscard]] std::string_view pathEvidenceLabel(cdc::SyncStatus status);
[[nodiscard]] std::string_view endpointLabel(const Node& node, const cdc::CdcPath* focus);
[[nodiscard]] std::string internalReaderSummary(const cdc::InternalResetReaders& readers);
[[nodiscard]] std::string equivalentControlSummary(const cdc::InternalResetReaders& readers);
[[nodiscard]] std::string resetRecognitionSummary(const cdc::ChainRecognitionLimit& limit);
[[nodiscard]] std::string dataRecognitionSummary(const cdc::ChainRecognitionLimit& limit);
[[nodiscard]] std::string outputStageLabel(std::size_t stages);
[[nodiscard]] std::string observedOutputLabel(const cdc::ObservedOutput& output);

struct BuildOptions {
    std::size_t maxPaths = 24; ///< related paths (structure, same destination) drawn at most
};

namespace detail {
struct FactoryIndex;
}

/// Builds schematics from one immutable result, which must outlive the factory.
/// The destination index is built once. The name index is built on the first
/// source-location lookup and is limited to likely queries in sparse results.
class SchematicFactory {
public:
    explicit SchematicFactory(const cdc::CdcResult& result);
    ~SchematicFactory();
    SchematicFactory(const SchematicFactory&) = delete;
    SchematicFactory& operator=(const SchematicFactory&) = delete;

    [[nodiscard]] Schematic build(std::size_t pathId, const BuildOptions& options = {}) const;

private:
    const cdc::CdcResult& result_;
    std::unique_ptr<detail::FactoryIndex> index_;
};

/// Builds the schematic of one path: the path itself, the other paths into
/// the same destination register pin (so logic that merges several sources
/// is complete), the members of its synchronizer structure (asynchronous
/// FIFO, handshake), the synchronizer stages, qualifier and reconvergence
/// points. Throws std::out_of_range for an unknown path id.
[[nodiscard]] Schematic buildForPath(const cdc::CdcResult& result, std::size_t pathId, const BuildOptions& options = {});

struct LayoutOptions {
    double charWidth = 7.0;   ///< approximate width of one label character
    double nodeHeight = 58.0; ///< enough room for endpoint, signal and clock labels
    double minNodeWidth = 108.0;
    double layerGap = 70.0;   ///< horizontal gap between layers
    double nodeGap = 26.0;    ///< vertical gap between nodes of a layer
    int orderingSweeps = 8;   ///< barycenter sweeps (down + up) for crossing reduction
};

/// Layered (Sugiyama-style) layout, left to right: cycle breaking by DFS,
/// longest-path layering (sources pulled next to their readers), dummy
/// nodes on long edges, barycenter crossing reduction, stacked coordinates.
/// Deterministic. Dummy nodes are kept in `nodes` (kind Dummy) so edges can
/// be routed through them; drawing code skips them.
void layout(Schematic& s, const LayoutOptions& options = {});

/// Renders any number of laid-out schematics with the same clock palette.
/// Keep the analysis result alive and immutable while using this renderer.
class SvgRenderer {
public:
    explicit SvgRenderer(const cdc::CdcResult& result);
    [[nodiscard]] std::string render(const Schematic& schematic) const;

private:
    const cdc::CdcResult& result_;
    std::vector<std::string_view> clocks_;
};

/// Renders a standalone SVG with clock-domain fills and path-status colors.
[[nodiscard]] std::string toSvg(const Schematic& s, const cdc::CdcResult& result);

/// Number of edge crossings between adjacent layers (for tests and tuning).
[[nodiscard]] std::size_t countCrossings(const Schematic& s);

} // namespace opencdc::schematic
