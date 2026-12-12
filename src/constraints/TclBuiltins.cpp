#include "constraints/TclBuiltins.h"

#include <Tcl/tcl.h>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>

namespace opencdc::constraints {
namespace {

struct ObjectRelease {
    void operator()(Tcl_Obj* object) const { Tcl_DecrRefCount(object); }
};

using TclObject = std::unique_ptr<Tcl_Obj, ObjectRelease>;

TclObject makeObject(std::string_view value) {
    auto* object = Tcl_NewStringObj(value.data(), static_cast<int>(value.size()));
    Tcl_IncrRefCount(object);
    return TclObject(object);
}

std::string objectText(Tcl_Obj* object) {
    int length = 0;
    const char* text = Tcl_GetStringFromObj(object, &length);
    return std::string(text, static_cast<std::size_t>(length));
}

TclListResult listElements(Tcl_Interp* interp, Tcl_Obj* object) {
    int count = 0;
    Tcl_Obj** elements = nullptr;
    if (Tcl_ListObjGetElements(interp, object, &count, &elements) != TCL_OK)
        return {{}, objectText(Tcl_GetObjResult(interp))};
    TclListResult result;
    result.words.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
        result.words.push_back(objectText(elements[i]));
    return result;
}

// Used for source locations after Tcl has validated the list. Quotes and
// braces group elements only at the start of an element.
std::size_t listElementLineOffset(std::string_view text, std::size_t index) {
    constexpr std::string_view space = " \t\n\r\v\f";
    std::size_t first = 0;
    for (std::size_t element = 0; ; ++element) {
        first = text.find_first_not_of(space, first);
        if (first == std::string_view::npos)
            return 0;
        if (element == index)
            return static_cast<std::size_t>(std::ranges::count(text.substr(0, first), '\n'));
        const bool braced = text[first] == '{';
        const bool quoted = text[first] == '"';
        std::size_t depth = braced ? 1 : 0;
        if (braced || quoted)
            ++first;
        while (first < text.size()) {
            const char current = text[first++];
            if (current == '\\' && first < text.size()) {
                ++first;
                continue;
            }
            if (braced && current == '{')
                ++depth;
            if ((braced && current == '}' && --depth == 0) ||
                (quoted && current == '"') || (!braced && !quoted && space.find(current) != std::string_view::npos))
                break;
        }
    }
}

Tcl_Interp* textInterpreter() {
    // Tcl interpreters belong to their creating thread. Reuse one for the
    // read-only text operations so list loops need no per-command interpreter.
    thread_local const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)>
        interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    Tcl_ResetResult(interp.get());
    return interp.get();
}

TclTextResult evalLiteralWords(Tcl_Interp* interp, std::string_view command, std::string_view subcommand,
                               std::span<const std::string> arguments) {
    std::vector<TclObject> words;
    words.reserve(arguments.size() + 2);
    words.push_back(makeObject(command));
    if (!subcommand.empty())
        words.push_back(makeObject(subcommand));
    for (const auto& argument : arguments)
        words.push_back(makeObject(argument));
    std::vector<Tcl_Obj*> objv;
    objv.reserve(words.size());
    for (const auto& word : words)
        objv.push_back(word.get());
    const int status = Tcl_EvalObjv(interp, static_cast<int>(objv.size()), objv.data(), TCL_EVAL_DIRECT);
    return {objectText(Tcl_GetObjResult(interp)), status != TCL_OK};
}

} // namespace

struct TclNameRegexp::State {
    std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp{Tcl_CreateInterp(), Tcl_DeleteInterp};
    TclObject pattern;
    Tcl_RegExp compiled{};
};

TclNameRegexp::TclNameRegexp(std::string_view pattern, bool nocase)
    : state_(std::make_unique<State>()) {
    const int flags = TCL_REG_ADVANCED | (nocase ? TCL_REG_NOCASE : 0);
    const auto original = makeObject(pattern);
    if (!Tcl_GetRegExpFromObj(state_->interp.get(), original.get(), flags))
        throw std::runtime_error(objectText(Tcl_GetObjResult(state_->interp.get())));
    std::string anchored = "\\A(?:";
    anchored += pattern;
    anchored += ")\\Z";
    state_->pattern = makeObject(anchored);
    state_->compiled = Tcl_GetRegExpFromObj(state_->interp.get(), state_->pattern.get(), flags);
    if (!state_->compiled)
        throw std::runtime_error(objectText(Tcl_GetObjResult(state_->interp.get())));
}

TclNameRegexp::~TclNameRegexp() = default;

bool TclNameRegexp::matches(std::string_view name) const {
    auto subject = makeObject(name);
    const int matched = Tcl_RegExpExecObj(state_->interp.get(), state_->compiled, subject.get(), 0, 0, 0);
    if (matched < 0)
        throw std::runtime_error(objectText(Tcl_GetObjResult(state_->interp.get())));
    return matched != 0;
}

TclRegexpResult runTclRegexp(std::span<const std::string> arguments) {
    const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    const auto error = [&] { return TclRegexpResult{objectText(Tcl_GetObjResult(interp.get())), {}, true}; };
    std::vector<TclObject> words;
    words.reserve(arguments.size() + 1);
    words.push_back(makeObject("regexp"));
    for (const auto& argument : arguments)
        words.push_back(makeObject(argument));

    enum Option { About, All, Expanded, Indices, Inline, Line, LineAnchor, LineStop, NoCase, Start, End };
    static constinit std::array<const char*, 12> options{
        "-about", "-all", "-expanded", "-indices", "-inline", "-line",
        "-lineanchor", "-linestop", "-nocase", "-start", "--", nullptr};
    bool about = false;
    std::size_t operand = 1;
    while (operand < words.size() && arguments[operand - 1].starts_with('-')) {
        int option = 0;
        if (Tcl_GetIndexFromObj(interp.get(), words[operand].get(), options.data(), "option", 0, &option) != TCL_OK)
            return error();
        ++operand;
        if (option == End)
            break;
        if (option == Start && operand < words.size())
            ++operand;
        about |= option == About;
    }

    // Capture names belong to the SDC interpreter. Give the native command
    // local names and transfer only the values it sets.
    std::vector<std::string> names;
    const std::size_t firstCapture = operand + 2;
    if (!about)
        for (std::size_t i = firstCapture; i < words.size(); ++i) {
            names.push_back("capture_" + std::to_string(i));
            words[i] = makeObject(names.back());
        }
    std::vector<Tcl_Obj*> objv;
    objv.reserve(words.size());
    for (const auto& word : words)
        objv.push_back(word.get());

    // Tcl receives a fixed command and literal argument objects. It never
    // parses the constraint script or evaluates text inside the arguments.
    if (Tcl_EvalObjv(interp.get(), static_cast<int>(objv.size()), objv.data(), TCL_EVAL_DIRECT) != TCL_OK)
        return error();
    TclRegexpResult result{objectText(Tcl_GetObjResult(interp.get())), {}, false};
    for (std::size_t i = 0; i < names.size(); ++i)
        if (auto* capture = Tcl_GetVar2Ex(interp.get(), names[i].c_str(), nullptr, TCL_GLOBAL_ONLY))
            result.captures.emplace_back(arguments[firstCapture + i - 1], objectText(capture));
    return result;
}

TclTextResult runTclPath(TclPathOperation operation, std::span<const std::string> arguments) {
    const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    constexpr std::array names{"dirname", "join", "normalize", "tail"};
    return evalLiteralWords(interp.get(), "file", names.at(static_cast<std::size_t>(operation)), arguments);
}

TclTextResult runTclText(TclTextOperation operation, std::span<const std::string> arguments) {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 10> names{{
        {"join", ""}, {"list", ""}, {"concat", ""}, {"llength", ""}, {"lindex", ""},
        {"string", "map"}, {"string", "compare"}, {"string", "length"}, {"string", "match"}, {"string", "equal"},
    }};
    const auto& [command, subcommand] = names.at(static_cast<std::size_t>(operation));
    return evalLiteralWords(textInterpreter(), command, subcommand, arguments);
}

TclSwitchResult selectTclSwitchBody(std::span<const std::string> arguments) {
    TclSwitchResult result;
    if (arguments.size() < 2) {
        result.error = "wrong # args: should be \"switch ?switches? string pattern body ... ?default body?\"";
        return result;
    }
    const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    enum Option { Exact, Glob, Regexp, NoCase, IndexVar, MatchVar, End };
    static constinit std::array<const char*, 8> options{
        "-exact", "-glob", "-regexp", "-nocase", "-indexvar", "-matchvar", "--", nullptr};
    constexpr std::array captureVariables{"switch_indices", "switch_matches"};
    std::array<std::optional<std::string>, captureVariables.size()> captureNames;
    std::vector<std::string> nativeArguments;
    std::size_t subject = 0;
    if (arguments.size() > 2) {
        while (subject < arguments.size() && arguments[subject].starts_with('-')) {
            const auto argument = makeObject(arguments[subject++]);
            int option = 0;
            if (Tcl_GetIndexFromObj(interp.get(), argument.get(), options.data(), "option", 0, &option) != TCL_OK) {
                result.error = objectText(Tcl_GetObjResult(interp.get()));
                return result;
            }
            if (option == End)
                break;
            nativeArguments.emplace_back(options[static_cast<std::size_t>(option)]);
            if (option == IndexVar || option == MatchVar) {
                if (subject == arguments.size()) {
                    result.error = "extra switch pattern with no body";
                    return result;
                }
                const auto capture = static_cast<std::size_t>(option - IndexVar);
                captureNames[capture] = arguments[subject++];
                nativeArguments.emplace_back(captureVariables[capture]);
            }
        }
    }
    if (subject + 1 >= arguments.size()) {
        result.error = "extra switch pattern with no body";
        return result;
    }
    nativeArguments.emplace_back("--");
    nativeArguments.push_back(arguments[subject]);
    const auto firstArm = subject + 1;
    const bool grouped = arguments.size() - firstArm == 1;
    TclListResult arms;
    if (grouped) {
        auto list = makeObject(arguments[firstArm]);
        arms = listElements(interp.get(), list.get());
        if (!arms.error.empty()) {
            result.error = std::move(arms.error);
            return result;
        }
    }
    else
        arms.words.assign(arguments.begin() + static_cast<std::ptrdiff_t>(firstArm), arguments.end());

    // Pass a single Tcl list after a fixed end-of-options marker. The native
    // interpreter can execute only a generated list command or fall through.
    auto markers = arms.words;
    for (std::size_t i = 1; i < markers.size(); i += 2)
        if (markers[i] != "-")
            markers[i] = "list " + std::to_string(i);
    nativeArguments.push_back(formatTclList(markers));
    const auto literalArguments = makeObject(formatTclList(nativeArguments));
    // System Tcl's switch needs a command frame when processing a grouped arm list.
    // Expand the literal arguments in a fixed script to establish that frame.
    if (!Tcl_SetVar2Ex(interp.get(), "switch_arguments", nullptr, literalArguments.get(),
                       TCL_GLOBAL_ONLY | TCL_LEAVE_ERR_MSG) ||
        Tcl_EvalEx(interp.get(), "switch {*}$switch_arguments", -1, TCL_EVAL_GLOBAL) != TCL_OK) {
        result.error = objectText(Tcl_GetObjResult(interp.get()));
        return result;
    }
    const auto selected = objectText(Tcl_GetObjResult(interp.get()));
    if (selected.empty())
        return result;
    const auto body = static_cast<std::size_t>(std::stoull(selected));
    result.body = std::move(arms.words.at(body));
    result.bodyArgument = grouped ? firstArm : firstArm + body;
    if (grouped)
        result.bodyListLineOffset = listElementLineOffset(arguments[firstArm], body);
    // Tcl writes indices before matches, including when both names alias.
    for (std::size_t i = 0; i < captureNames.size(); ++i)
        if (captureNames[i])
            if (auto* value = Tcl_GetVar2Ex(interp.get(), captureVariables[i], nullptr, TCL_GLOBAL_ONLY))
                result.captures.emplace_back(std::move(*captureNames[i]), objectText(value));
    return result;
}

TclReturnOptions parseTclReturnOptions(std::span<const std::string> options) {
    const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    Tcl_CmdInfo command{};
    if (!Tcl_GetCommandInfo(interp.get(), "return", &command) || !command.objProc)
        return {0, 0, "the Tcl return command is unavailable"};
    constexpr std::string_view payload = "OpenCDC return payload";
    std::vector<TclObject> words;
    words.reserve(options.size() + 2);
    words.push_back(makeObject("return"));
    for (const auto& option : options)
        words.push_back(makeObject(option));
    words.push_back(makeObject(payload));
    std::vector<Tcl_Obj*> objv;
    objv.reserve(words.size());
    for (const auto& word : words)
        objv.push_back(word.get());

    // Calling the built-in directly lets OpenCDC, rather than Tcl's outer
    // evaluation frame, consume the return level. The payload stays in OpenCDC.
    const int status = command.objProc(command.objClientData, interp.get(), static_cast<int>(objv.size()), objv.data());
    const auto result = objectText(Tcl_GetObjResult(interp.get()));
    if (result != payload)
        return {0, 0, result.empty() ? "invalid Tcl return options" : result};
    TclObject dictionary(Tcl_GetReturnOptions(interp.get(), status));
    Tcl_IncrRefCount(dictionary.get());
    TclReturnOptions parsed;
    const auto read = [&](std::string_view name, int& value) {
        const auto key = makeObject(name);
        Tcl_Obj* entry = nullptr;
        return Tcl_DictObjGet(interp.get(), dictionary.get(), key.get(), &entry) == TCL_OK && entry &&
               Tcl_GetIntFromObj(interp.get(), entry, &value) == TCL_OK;
    };
    if (!read("-code", parsed.code) || !read("-level", parsed.level))
        return {0, 0, "Tcl did not provide a valid completion code and return level"};
    return parsed;
}

TclListResult parseTclList(std::string_view text) {
    auto* interp = textInterpreter();
    const auto object = makeObject(text);
    return listElements(interp, object.get());
}

std::string formatTclList(std::span<const std::string> words) {
    auto* interp = textInterpreter();
    TclObject list(Tcl_NewListObj(0, nullptr));
    Tcl_IncrRefCount(list.get());
    for (const auto& word : words) {
        const auto element = makeObject(word);
        Tcl_ListObjAppendElement(interp, list.get(), element.get());
    }
    return objectText(list.get());
}

TclListResult matchTclArrayKeys(std::span<const std::string> keys, std::span<const std::string> selector) {
    const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    const auto array = makeObject("entries");
    const auto value = makeObject("");
    for (const auto& key : keys) {
        const auto element = makeObject(key);
        if (!Tcl_ObjSetVar2(interp.get(), array.get(), element.get(), value.get(), TCL_LEAVE_ERR_MSG))
            return {{}, objectText(Tcl_GetObjResult(interp.get()))};
    }
    // The Tcl interpreter sees only the fixed command and literal arguments.
    const auto command = makeObject("array");
    const auto operation = makeObject("names");
    std::vector<TclObject> arguments;
    arguments.reserve(selector.size());
    std::vector<Tcl_Obj*> objv{command.get(), operation.get(), array.get()};
    for (const auto& option : selector) {
        arguments.push_back(makeObject(option));
        objv.push_back(arguments.back().get());
    }
    if (Tcl_EvalObjv(interp.get(), static_cast<int>(objv.size()), objv.data(), TCL_EVAL_DIRECT) != TCL_OK)
        return {{}, objectText(Tcl_GetObjResult(interp.get()))};
    return listElements(interp.get(), Tcl_GetObjResult(interp.get()));
}

} // namespace opencdc::constraints
