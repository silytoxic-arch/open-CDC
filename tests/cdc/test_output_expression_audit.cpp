#include "CdcTestUtil.h"

#include <array>
#include <functional>

using namespace opencdc;
using namespace opencdc::cdc;
using namespace opencdc::test::cdc;

namespace {
struct Term {
    std::string text;
    unsigned truth;
};
// Truth-table bit i represents m=(i&1), s=(i>>1). This oracle does not
// inspect the extracted IR or reuse the analyzer's dependency tracing.
const std::array<Term, 6> terms{{{"m", 0b1010}, {"s", 0b1100}, {"~m", 0b0101},
                                {"~s", 0b0011}, {"1'b0", 0}, {"1'b1", 15}}};
bool readsFirst(unsigned truth) {
    return ((truth ^ (truth >> 1)) & 0b0101) != 0;
}
CdcRun expressionRun(const std::string& expression, const std::string& declaration = {}) {
    return analyze("module top(input a,b,d,output leak);reg m,s;"
                   "always @(posedge b)begin m<=d;s<=m;end " + declaration +
                   " assign leak=" + expression + ";endmodule\n",
                   "create_clock -name A -period 10 [get_ports a]\n"
                   "create_clock -name B -period 13 [get_ports b]\n"
                   "set_clock_groups -asynchronous -group [get_clocks A] -group [get_clocks B]\n"
                   "set_input_delay -clock A 0 [get_ports d]\n");
}
void checkEarly(const std::string& expression, const std::string& declaration = {}) {
    INFO(declaration << " output=" << expression);
    const auto run = expressionRun(expression, declaration);
    REQUIRE(run.built.design->unsupported.empty());
    REQUIRE(run.cdc->paths.size() == 1);
    const auto& path = run.cdc->paths.front();
    CHECK(hasHit(path, "CDC-002"));
    CHECK(path.status == AnalysisStatus::Violation);
}
} // namespace

TEST_CASE("First-stage output taps survive Boolean expression transformations", "[cdc][output-expression-audit]") {
    struct Op { const char* text; std::function<unsigned(unsigned, unsigned)> truth; };
    const std::array<Op, 7> ops{{
        {"&", [](unsigned a, unsigned b) { return a & b; }},
        {"|", [](unsigned a, unsigned b) { return a | b; }},
        {"^", [](unsigned a, unsigned b) { return a ^ b; }},
        {"==", [](unsigned a, unsigned b) { return (~(a ^ b)) & 15; }},
        {"!=", [](unsigned a, unsigned b) { return a ^ b; }},
        {"&&", [](unsigned a, unsigned b) { return a & b; }},
        {"||", [](unsigned a, unsigned b) { return a | b; }}
    }};
    unsigned checked = 0;
    for (const auto& a : terms)
        for (const auto& b : terms)
            for (const auto& op : ops)
                if (readsFirst(op.truth(a.truth, b.truth))) {
                    checkEarly("(" + a.text + " " + op.text + " " + b.text + ")");
                    ++checked;
                }
    for (std::size_t selector = 0; selector < 4; ++selector)
        for (const auto& yes : terms)
            for (const auto& no : terms) {
                const auto& select = terms[selector];
                const auto truth = (select.truth & yes.truth) | ((~select.truth) & no.truth);
                if (readsFirst(truth)) {
                    checkEarly("(" + select.text + " ? " + yes.text + " : " + no.text + ")");
                    ++checked;
                }
            }
    CHECK(checked == 196);
}

TEST_CASE("First-stage output taps survive lookup address and range transformations", "[cdc][output-expression-audit]") {
    const std::array<std::pair<const char*, const char*>, 4> forms{{
        {"[3:0]", "{s,m}"}, {"[0:3]", "{s,m}"},
        {"[-1:-4]", "$signed({1'b1,s,m})"}, {"[-4:-1]", "$signed({1'b1,s,m})"}
    }};
    unsigned checked = 0;
    for (unsigned truth = 0; truth < 16; ++truth) {
        if (!readsFirst(truth))
            continue;
        for (const auto& [range, index] : forms) {
            checkEarly(std::string("lookup[") + index + "]",
                       std::string("wire ") + range + " lookup = 4'd" + std::to_string(truth) + ";");
            ++checked;
        }
    }
    CHECK(checked == 48);
}

TEST_CASE("Verified late outputs remain clean beside expression audit cases", "[cdc][output-expression-audit]") {
    for (const auto& expression : {"s", "~s", "1'b0", "1'b1"}) {
        INFO(expression);
        const auto run = expressionRun(expression);
        if (expression[0] == '1') {
            CHECK(run.cdc->paths.empty()); // dead chain is removed by elaboration
            continue;
        }
        REQUIRE(run.cdc->paths.size() == 1);
        const auto& path = run.cdc->paths.front();
        CHECK_FALSE(hasHit(path, "CDC-002"));
        CHECK(path.status == AnalysisStatus::Safe);
        CHECK_FALSE(path.hasUnverifiedProtocol());
    }
}
