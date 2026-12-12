#include "frontend/slang_adapter/IrBuilder.h"

#include <slang/ast/EvalContext.h>
#include <slang/ast/expressions/AssignmentExpressions.h>
#include <slang/ast/expressions/CallExpression.h>
#include <slang/ast/expressions/MiscExpressions.h>
#include <slang/ast/types/AllTypes.h>

#include <algorithm>
#include <charconv>
#include <cctype>

namespace opencdc::frontend::detail {
namespace {

using namespace ir;

unsigned hexDigit(char ch) {
    if (ch >= '0' && ch <= '9')
        return static_cast<unsigned>(ch - '0');
    if (ch >= 'a' && ch <= 'f')
        return static_cast<unsigned>(ch - 'a' + 10);
    if (ch >= 'A' && ch <= 'F')
        return static_cast<unsigned>(ch - 'A' + 10);
    return 16;
}

std::optional<ConstBits> memoryWord(std::string_view token, std::uint32_t width, bool hex) {
    ConstBits result(width, Logic::L0);
    std::uint32_t bit = 0;
    bool hasDigit = false;
    Logic padding = Logic::L0;
    for (auto it = token.rbegin(); it != token.rend(); ++it) {
        if (*it == '_' && it + 1 != token.rend())
            continue;
        const auto digit = hexDigit(*it);
        const bool unknown = *it == 'X' || *it == 'x';
        const bool highZ = *it == 'Z' || *it == 'z';
        if (digit >= (hex ? 16U : 2U) && !unknown && !highZ)
            return std::nullopt;
        hasDigit = true;
        padding = unknown ? Logic::X : highZ ? Logic::Z : Logic::L0;
        for (unsigned k = 0; k < (hex ? 4U : 1U) && bit < width; ++k, ++bit)
            result[bit] = unknown || highZ ? padding : ((digit >> k) & 1U) ? Logic::L1 : Logic::L0;
    }
    if (!hasDigit)
        return std::nullopt;
    for (; bit < width; ++bit)
        result[bit] = padding;
    return result;
}

bool white(char ch) {
    return std::isspace(static_cast<unsigned char>(ch)) != 0;
}

std::optional<std::string_view> nextToken(std::string_view& remaining) {
    for (;;) {
        while (!remaining.empty() && white(remaining.front()))
            remaining.remove_prefix(1);
        if (remaining.starts_with("//")) {
            const auto end = remaining.find_first_of("\r\n");
            remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end);
        }
        else if (remaining.starts_with("/*")) {
            const auto end = remaining.find("*/", 2);
            if (end == std::string_view::npos)
                return std::nullopt;
            remaining.remove_prefix(end + 2);
        }
        else {
            break;
        }
    }
    if (remaining.empty())
        return std::string_view{};
    const auto end = std::ranges::find_if(remaining, [](char ch) { return white(ch) || ch == '/'; });
    if (end == remaining.begin())
        return std::nullopt;
    const auto length = static_cast<std::size_t>(end - remaining.begin());
    const auto token = remaining.substr(0, length);
    remaining.remove_prefix(length);
    return token;
}

} // namespace

void BodyBuilder::loadMemoryFile(const sast::CallExpression& call) {
    const auto args = call.arguments();
    const auto where = call.sourceRange.start();
    const auto name = std::string(call.getSubroutineName());
    const auto* target = args.size() >= 2 ? &args[1]->unwrapImplicitConversions() : nullptr;
    if (target && target->kind == sast::ExpressionKind::Assignment)
        target = &target->as<sast::AssignmentExpression>().left().unwrapImplicitConversions();
    const auto* symbol = target && target->kind == sast::ExpressionKind::NamedValue
        ? &target->as<sast::NamedValueExpression>().symbol : nullptr;
    const auto netId = symbol ? netFor(*symbol) : std::nullopt;
    const auto refuse = [&](const std::string& reason) {
        if (netId)
            unverifiedInitialValues_.insert(*netId);
        warn("IR-MEMORY-INIT", Severity::Warning, name + ": " + reason, where);
    };
    if (!inInitial_)
        return refuse("a memory load outside a time-zero initial block is unverified");
    if (!netId)
        return refuse("expected a named memory array");
    const auto& type = symbol->getType().getCanonicalType();
    if (type.kind != sast::SymbolKind::FixedSizeUnpackedArrayType ||
        !type.as<sast::FixedSizeUnpackedArrayType>().elementType.isIntegral())
        return refuse("expected a fixed one-dimensional unpacked array of packed words");

    sast::EvalContext context(sym_);
    const auto filename = args[0]->eval(context);
    // slang represents untyped Verilog string literals as packed integers.
    auto pathText = filename.isString() ? filename.str() : std::string{};
    if (filename.isInteger() && !filename.integer().hasUnknown())
        pathText = filename.convertToStr().str();
    if (pathText.empty() || pathText.find('\0') != std::string::npos)
        return refuse("expected a nonempty constant filename");

    const auto net = body_.net(*netId);
    const auto low = std::min(net.msb, net.lsb);
    const auto high = std::max(net.msb, net.lsb);
    const auto addressArg = [&](std::size_t index, std::int64_t fallback) -> std::optional<std::int64_t> {
        if (args.size() <= index)
            return fallback;
        const auto value = args[index]->eval(context);
        return value.isInteger() ? value.integer().as<std::int64_t>() : std::nullopt;
    };
    const auto start = addressArg(2, low);
    const auto finish = addressArg(3, high);
    const auto validAddress = [&](std::int64_t address) { return address >= low && address <= high; };
    if (!start || !finish || !validAddress(*start) || !validAddress(*finish))
        return refuse("start or finish address is unknown or outside the memory bounds");

    namespace fs = std::filesystem;
    const auto& input = owner_.input();
    const auto source = fs::path(loc(where).file).parent_path();
    const fs::path requested(pathText);
    std::vector<fs::path> candidates;
    if (requested.is_absolute())
        candidates.push_back(requested);
    else {
        if (!input.projectDirectory.empty())
            candidates.push_back(input.projectDirectory / requested);
        if (!source.empty())
            candidates.push_back(source / requested);
        for (const auto& include : input.includeDirs)
            candidates.push_back(include / requested);
    }
    std::optional<DecodedText> file;
    fs::path opened;
    for (const auto& candidate : candidates) {
        std::error_code error;
        if (!fs::is_regular_file(candidate, error))
            continue;
        file = readSourceText(candidate, input.frontendInputs);
        opened = candidate;
        break;
    }
    if (!file)
        return refuse("could not read memory file '" + pathText + "'");

    const auto first = std::min(*start, *finish);
    const auto last = std::max(*start, *finish);
    const int step = *start <= *finish ? 1 : -1;
    const bool hex = name == "$readmemh";
    std::string_view remaining = file->utf8;
    std::int64_t address = *start;
    bool explicitlyAddressed = false;
    std::vector<std::pair<std::uint32_t, ConstBits>> words;
    const auto invalidData = [&] {
        refuse("invalid data or address in '" + opened.generic_string() + "'");
    };
    for (;;) {
        owner_.checkpoint();
        const auto token = nextToken(remaining);
        if (!token)
            return invalidData();
        if (token->empty())
            break;
        if (token->front() == '@') {
            explicitlyAddressed = true;
            const auto parsed = std::from_chars(token->data() + 1, token->data() + token->size(), address, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != token->data() + token->size() ||
                address < first || address > last)
                return invalidData();
            continue;
        }
        if (address < first || address > last)
            return invalidData();
        auto word = memoryWord(*token, net.elemWidth, hex);
        if (!word)
            return invalidData();
        const auto index = static_cast<std::uint32_t>(net.msb >= net.lsb ? address - net.lsb : net.lsb - address);
        words.emplace_back(index * net.elemWidth, std::move(*word));
        address += step;
    }
    if (!explicitlyAddressed && words.size() < static_cast<std::uint64_t>(last - first) + 1)
        warn("IR-MEMORY-INIT", Severity::Warning, name + ": memory file '" + opened.generic_string() +
             "' ends before the requested address range is filled", where);
    for (const auto& [offset, word] : words) {
        owner_.checkpoint();
        auto destination = wholeTarget(symbol, net.elemWidth);
        destination.offset = offset;
        assignTargets({destination}, SigSpec::constant(word), false, where);
    }
}

void BodyBuilder::materializeInitialValues() {
    for (const auto net : unverifiedInitialValues_) {
        body_.net(net).init.reset();
    }

    std::unordered_map<NetId, BitMask> readOnly;
    for (std::size_t index = 0; index < body_.nets.size(); ++index) {
        const NetId id{static_cast<std::uint32_t>(index)};
        const auto& net = body_.net(id);
        if (!net.init)
            continue;
        if (auto initial = initialStates_.find(id); initial != initialStates_.end())
            readOnly.emplace(id, std::move(initial->second.known));
        else
            readOnly.emplace(id, BitMask(net.width, true));
    }
    std::unordered_map<NetId, NetId> original;
    for (const auto& [symbol, memory] : sharedMem_) {
        const auto root = memory.copies.front();
        for (const auto copy : std::span(memory.copies).subspan(1)) {
            if (unverifiedInitialValues_.contains(root))
                body_.net(copy).init.reset();
            readOnly.erase(copy);
            if (readOnly.contains(root))
                original.emplace(copy, root);
        }
    }
    if (readOnly.empty())
        return;

    body_.visitDrivenSignals([&](const SigSpec& signal) {
        for (const auto& part : signal.chunks()) {
            if (part.isConst())
                continue;
            const auto found = original.find(part.net);
            const auto net = found == original.end() ? part.net : found->second;
            if (auto remaining = readOnly.find(net); remaining != readOnly.end()) {
                auto& mask = remaining->second;
                const auto end = std::min<std::size_t>(mask.size(), part.offset + part.width);
                if (part.offset < end)
                    std::fill(mask.begin() + static_cast<BitMask::difference_type>(part.offset),
                              mask.begin() + static_cast<BitMask::difference_type>(end), false);
            }
        }
    });

    // Use net declaration order so reporting does not depend on the hash table.
    for (std::size_t index = 0; index < body_.nets.size(); ++index) {
        const NetId id{static_cast<std::uint32_t>(index)};
        const auto remaining = readOnly.find(id);
        if (remaining == readOnly.end())
            continue;
        const auto& net = body_.net(id);
        const auto& mask = remaining->second;
        for (std::uint32_t first = 0; first < mask.size();) {
            owner_.checkpoint();
            if (!mask[first]) {
                ++first;
                continue;
            }
            auto end = first + 1;
            while (end < mask.size() && mask[end])
                ++end;
            const auto width = end - first;
            body_.connections.push_back({SigSpec::net(id, width, first),
                SigSpec::constant(net.init->extract(first, width)), ConnKind::Assign, net.loc});
            first = end;
        }
    }
}

} // namespace opencdc::frontend::detail
