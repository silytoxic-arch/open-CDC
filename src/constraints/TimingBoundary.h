#pragma once

namespace opencdc::constraints {

/// Input that terminates a timing declaration outside the fabric register graph.
enum class TimingBoundary { None, ConfigurationClock, PhyReset };

} // namespace opencdc::constraints
