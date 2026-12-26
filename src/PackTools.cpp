#include "optimizer/PackTools.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <set>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace eo {
using nlohmann::json;
namespace fs = std::filesystem;
namespace {
constexpr std::size_t max_files = 2048;
constexpr std::size_t max_file_size = 32 * 1024 * 1024;
constexpr std::size_t max_total_size = 128 * 1024 * 1024;

std::string utf8(const fs::path &path) {
    const auto encoded = path.generic_u8string();
    return {encoded.begin(), encoded.end()};
}

bool linked(const fs::path &path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) throw std::runtime_error("Could not inspect pack path");
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    return fs::is_symlink(fs::symlink_status(path));
#endif
}

std::vector<fs::path> pack_files(const fs::path &root) {
    if (linked(root) || !fs::is_directory(root))
        throw std::runtime_error("Expected an ordinary pack directory");
    std::vector<fs::path> files;
    files.reserve(64);
    std::uintmax_t total = 0;
    std::size_t entries = 0;
    for (const auto &entry : fs::recursive_directory_iterator(root)) {
        if (++entries > max_files || linked(entry.path()))
            throw std::runtime_error("Pack contains links or exceeds the entry limit");
        const auto status = entry.symlink_status();
        if (fs::is_symlink(status)) throw std::runtime_error("Pack contains links or exceeds the entry limit");
        if (fs::is_directory(status)) continue;
        if (!fs::is_regular_file(status)) throw std::runtime_error("Pack contains a nonregular file");
        const auto size = entry.file_size();
        if (size > max_file_size || (total += size) > max_total_size)
            throw std::runtime_error("Pack exceeds the size limit");
        files.push_back(entry.path());
    }
    std::ranges::sort(files);
    return files;
}

struct Token {
    std::string_view text;
    std::size_t line;
    bool literal{};
};

std::vector<Token> tokens(std::string_view source) {
    std::vector<Token> result;
    result.reserve(std::min<std::size_t>(source.size() / 6 + 8, 100000));
    std::size_t line = 1;
    const auto word = [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '$'; };
    for (std::size_t i = 0; i < source.size();) {
        const auto c = source[i];
        const auto remain = source.substr(i);
        if (std::isspace(static_cast<unsigned char>(c))) { line += c == '\n'; ++i; continue; }
        if (remain.starts_with("//")) {
            const auto end = source.find('\n', i);
            i = end == source.npos ? source.size() : end;
            continue;
        }
        if (remain.starts_with("/*")) {
            const auto end = source.find("*/", i + 2);
            if (end == source.npos) throw std::runtime_error("Unterminated comment");
            line += std::ranges::count(source.substr(i, end + 2 - i), '\n');
            i = end + 2;
            continue;
        }
        const auto last = result.empty() ? std::string_view{} : result.back().text;
        const bool regex = c == '/' && (last.empty() || last == "=" || last == "(" || last == "," ||
            last == "[" || last == ":" || last == "{" || last == "return");
        if (c == '\'' || c == '"' || c == '`' || regex) {
            const auto start = ++i;
            const auto first_line = line;
            bool bracket = false;
            for (; i < source.size(); ++i) {
                if (source[i] == '\\' && i + 1 < source.size()) { line += source[i + 1] == '\n'; ++i; continue; }
                if (regex && source[i] == '[') bracket = true;
                else if (regex && source[i] == ']') bracket = false;
                else if (source[i] == c && !bracket) break;
                line += source[i] == '\n';
            }
            if (i == source.size()) throw std::runtime_error("Unterminated literal");
            result.push_back({c == '`' || regex ? std::string_view{} : source.substr(start, i - start), first_line, true});
            ++i;
        } else {
            const auto start = i++;
            if (word(c)) while (i < source.size() && word(source[i])) ++i;
            result.push_back({source.substr(start, i - start), line});
        }
        if (result.size() > 100000) throw std::runtime_error("Source exceeds the token limit");
    }
    return result;
}

struct Rule {
    std::string_view call, observation, suggestion;
    unsigned threshold;
};
constexpr Rule rules[] = {
    {"getDimension", "repeated_dimension_resolution", "Reuse a validated dimension reference within the same operation.", 2},
    {"getEntities", "entity_enumeration", "Use equivalent native query filters where possible and verify ordered result parity.", 1},
    {"getDynamicProperty", "repeated_property_read", "Review repeated reads for intervening writes before reusing a result.", 2},
    {"getBlock", "repeated_block_read", "Review repeated block reads and mutation visibility within the callback.", 2},
    {"runCommand", "command_execution", "Profile repeated command dispatch and compare an equivalent supported Script API call.", 1},
    {"runInterval", "scheduled_polling", "Check polling cadence and assess event-driven alternatives with timing parity.", 1},
    {"runTimeout", "deferred_callbacks", "Check whether the callbacks can share a schedule without changing execution order.", 2},
    {"setDynamicProperty", "repeated_property_write", "Check for redundant writes and keep required persistence semantics.", 2},
    {"filter", "repeated_filtering", "Profile collection passes and compare a fused traversal that preserves result order.", 2},
    {"stringify", "repeated_json_serialization", "Reuse serialized data only if the input and serialization options are unchanged.", 2},
    {"subscribe", "event_subscription", "Review registrations for overlapping callbacks and lifetime cleanup.", 2},
    {"warn", "logging", "Check logging volume and retain actionable diagnostics.", 2},
};

void inspect_source(const fs::path &path, const std::string &relative, json &suggestions) {
    const auto source = read_bounded(path, 512 * 1024);
    const auto code = tokens(source);
    std::set<std::string_view> world, system;
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        if (code[i].literal || code[i].text != "import" || code[i + 1].text != "{") continue;
        const auto first = i + 2;
        auto j = first;
        for (; j < code.size() && j < first + 64 && !code[j].literal && code[j].text != "}"; ++j) {}
        if (j + 2 >= code.size() || code[j].text != "}" || code[j + 1].text != "from" ||
            !code[j + 2].literal || code[j + 2].text != "@minecraft/server") continue;
        for (auto k = first; k < j; ++k) {
            auto *bindings = code[k].text == "world" ? &world : code[k].text == "system" ? &system : nullptr;
            const auto alias = k + 2 < j && code[k + 1].text == "as" ? code[k + 2].text : code[k].text;
            if (bindings && (k == first || code[k - 1].text == ",")) bindings->insert(alias);
        }
        i = j + 2;
    }
    for (const auto &rule : rules) {
        std::size_t count = 0, first_line = 0;
        bool broad_query = false;
        for (std::size_t i = 2; i + 1 < code.size(); ++i) {
            if (code[i].literal || code[i].text != rule.call || code[i - 1].literal || code[i - 1].text != "." ||
                code[i + 1].literal || code[i + 1].text != "(") continue;
            if (rule.call == "getDimension" && !world.contains(code[i - 2].text)) continue;
            if ((rule.call == "runInterval" || rule.call == "runTimeout") && !system.contains(code[i - 2].text)) continue;
            if (rule.call == "stringify" && code[i - 2].text != "JSON") continue;
            if (rule.call == "warn" && code[i - 2].text != "console") continue;
            if (rule.call == "getEntities" && i + 2 < code.size() && code[i + 2].text == ")") broad_query = true;
            if (!count++) first_line = code[i].line;
        }
        if (count < rule.threshold) continue;
        std::size_t at = 0;
        for (std::size_t row = 1; row < first_line; ++row) at = source.find('\n', at) + 1;
        const auto end = source.find('\n', at);
        const auto excerpt = source.substr(at, std::min<std::size_t>(end - at, 180));
        suggestions.push_back({{"file", relative}, {"line", first_line}, {"excerpt", excerpt},
            {"observation", broad_query ? "unfiltered_entity_query" : rule.observation}, {"sites_in_file", count},
            {"confidence", "static_hint"}, {"suggestion", rule.suggestion},
            {"tradeoff", "Caching, batching and event changes can alter state visibility, callbacks or result ordering."},
            {"verification", "Confirm binding and control flow. Compare the same behavior and completed work in isolation."}});
    }
}

#ifdef _WIN32
std::string sha256(const fs::path &file) {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("Could not initialize Windows SHA-256");
    const auto close = [&] {
        if (hash) BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
    };
    try {
        if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) < 0)
            throw std::runtime_error("Could not create Windows SHA-256 context");
        std::ifstream input(file, std::ios::binary);
        if (!input) throw std::runtime_error("Could not open file for hashing");
        std::array<unsigned char, 65536> buffer{};
        while (input.read(reinterpret_cast<char *>(buffer.data()), buffer.size()) || input.gcount()) {
            if (BCryptHashData(hash, buffer.data(), static_cast<ULONG>(input.gcount()), 0) < 0)
                throw std::runtime_error("Could not hash file");
        }
        if (input.bad()) throw std::runtime_error("Could not read file for hashing");
        std::array<unsigned char, 32> digest{};
        if (BCryptFinishHash(hash, digest.data(), digest.size(), 0) < 0)
            throw std::runtime_error("Could not finalize SHA-256");
        std::string result;
        for (const auto byte : digest) {
            constexpr auto hex = "0123456789abcdef";
            result += hex[byte >> 4];
            result += hex[byte & 15];
        }
        close();
        return result;
    } catch (...) {
        close();
        throw;
    }
}

void bake(const fs::path &executable, const fs::path &root, const fs::path &configuration) {
    auto arguments = L"\"" + executable.wstring() + L"\" \"PackOptimizerConfigPath=" + configuration.wstring() + L"\"";
    const auto job = CreateJobObjectW(nullptr, nullptr);
    if (!job) throw std::runtime_error("Could not create an isolated pack process job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !CreateProcessW(executable.c_str(), arguments.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, root.c_str(), &startup, &process)) {
        CloseHandle(job);
        throw std::runtime_error("Could not launch the pack optimizer");
    }
    const bool assigned = AssignProcessToJobObject(job, process.hProcess) != FALSE;
    if (!assigned) TerminateProcess(process.hProcess, 1);
    const bool finished = assigned && ResumeThread(process.hThread) != DWORD(-1) &&
                          WaitForSingleObject(process.hProcess, 180000) == WAIT_OBJECT_0;
    DWORD exit_code = 1;
    if (finished) GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(job);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (!finished || exit_code != 0)
        throw std::runtime_error("Pack optimizer failed, could not be isolated, or timed out");
}

json inventory(const fs::path &root) {
    auto result = json::object();
    for (const auto &file : pack_files(root)) {
        result[utf8(file.lexically_relative(root))] = {{"sha256", sha256(file)}, {"bytes", fs::file_size(file)}};
    }
    return result;
}
#endif
}

json inspect_pack(const fs::path &pack) {
    const auto files = pack_files(pack);
    if (!std::ranges::binary_search(files, pack / "manifest.json"))
        throw std::runtime_error("Expected manifest.json in the selected pack");
    const auto manifest = json::parse(read_bounded(pack / "manifest.json", 1024 * 1024));
    const auto &header = manifest.at("header");
    const auto &modules = manifest.at("modules");
    if (!modules.is_array() || !header.is_object()) throw std::runtime_error("Expected a pack manifest");
    json entries = json::array(), findings = json::array(), limitations = json::array();
    for (const auto &module : modules) {
        if (module.value("type", std::string{}) != "script") continue;
        const auto entry_text = module.at("entry").get<std::string>();
        const auto entry = fs::path(std::u8string(entry_text.begin(), entry_text.end())).lexically_normal();
        if (entry.empty() || entry.has_root_path() || *entry.begin() == ".." ||
            !std::ranges::binary_search(files, pack / entry)) {
            limitations.push_back("Script entry missing or outside the authorized pack");
        } else {
            entries.push_back(utf8(entry));
        }
    }
    if (!entries.empty()) {
        for (const auto &file : files) {
            if (file.extension() != ".js" && file.extension() != ".mjs") continue;
            const auto relative = utf8(file.lexically_relative(pack));
            try {
                inspect_source(file, relative, findings);
            } catch (const std::exception &) {
                limitations.push_back(relative + " exceeded a source limit or could not be tokenized");
            }
            if (findings.size() >= 256) break;
        }
    }
    auto dependencies = manifest.value("dependencies", json::array());
    if (!dependencies.is_array()) throw std::runtime_error("Expected manifest dependencies array");
    auto compatibility = json::array();
    for (const auto &dependency : dependencies) {
        if (dependency.value("module_name", std::string{}) == "@minecraft/server" &&
            dependency.value("version", json(nullptr)) != "2.11.0") {
            compatibility.push_back("Review the declared @minecraft/server version against the tested stable 2.11.0 baseline.");
        }
    }
    std::size_t entity_definitions = 0;
    for (const auto &file : files) {
        const auto relative = file.lexically_relative(pack);
        if (*relative.begin() == "entities" && file.extension() == ".json") ++entity_definitions;
    }
    return {{"schema_version", 1}, {"pack_id", header.at("uuid")}, {"pack_version", header.at("version")},
            {"dependencies", std::move(dependencies)}, {"script_entries", entries},
            {"compatibility_notes", std::move(compatibility)},
            {"entity_definition_files", entity_definitions}, {"source_findings", findings}, {"limitations", limitations},
            {"profile_evidence", nullptr}};
}

json inspect_pack_dependencies(const std::vector<fs::path> &packs) {
    if (packs.empty() || packs.size() > 200) throw std::runtime_error("Select between 1 and 200 pack directories");
    const auto uuid = [](const json &value) {
        auto text = value.get<std::string>();
        if (text.size() != 36) throw std::runtime_error("Invalid manifest UUID");
        for (std::size_t index = 0; index < text.size(); ++index) {
            const auto ch = static_cast<unsigned char>(text[index]);
            const bool separator = index == 8 || index == 13 || index == 18 || index == 23;
            if (separator ? ch != '-' : !std::isxdigit(ch)) throw std::runtime_error("Invalid manifest UUID");
            text[index] = static_cast<char>(std::tolower(ch));
        }
        return text;
    };
    const auto version = [](const json &value) {
        if (!value.is_array() || value.size() != 3 ||
            !std::ranges::all_of(value, [](const auto &part) {
                return part.is_number_integer() && part >= 0 && part <= 2147483647;
            }))
            throw std::runtime_error("Expected a three-part numeric manifest version");
        return value;
    };
    struct Pack {
        std::string id;
        json version;
        json dependencies;
    };
    std::vector<Pack> manifests;
    manifests.reserve(packs.size());
    std::map<std::string, std::vector<std::size_t>> providers;
    for (const auto &folder : packs) {
        const auto path = folder / "manifest.json";
        if (linked(folder) || !fs::is_directory(folder) || linked(path) || !fs::is_regular_file(path))
            throw std::runtime_error("Expected an ordinary pack manifest");
        const auto manifest = json::parse(read_bounded(path, 1024 * 1024));
        if (manifest.at("format_version") != 2) throw std::runtime_error("Expected a version 2 manifest");
        const auto &header = manifest.at("header");
        auto dependencies = manifest.value("dependencies", json::array());
        if (!dependencies.is_array() || dependencies.size() > 256)
            throw std::runtime_error("Expected at most 256 manifest dependencies");
        auto id = uuid(header.at("uuid"));
        providers[id].push_back(manifests.size());
        manifests.push_back({std::move(id), version(header.at("version")), std::move(dependencies)});
    }
    json findings = json::array(), modules = json::array();
    std::vector<std::vector<std::size_t>> dependents(manifests.size());
    std::vector<std::size_t> remaining(manifests.size());
    for (const auto &[id, matches] : providers)
        if (matches.size() > 1) findings.push_back({{"uuid", id}, {"issue", "duplicate_uuid"}});
    for (std::size_t index = 0; index < manifests.size(); ++index) {
        const auto &pack = manifests[index];
        for (const auto &dependency : pack.dependencies) {
            if (dependency.contains("module_name")) {
                modules.push_back({{"pack_uuid", pack.id}, {"requirement", dependency}});
                continue;
            }
            const auto id = uuid(dependency.at("uuid"));
            const auto required = version(dependency.at("version"));
            const auto found = providers.find(id);
            if (found == providers.end() || found->second.size() != 1) {
                findings.push_back({{"pack_uuid", pack.id}, {"dependency_uuid", id},
                                    {"issue", found == providers.end() ? "missing_dependency" : "ambiguous_dependency"}});
                continue;
            }
            const auto target = found->second.front();
            if (manifests[target].version != required) {
                findings.push_back({{"pack_uuid", pack.id}, {"dependency_uuid", id}, {"required", required},
                                    {"declared", manifests[target].version}, {"issue", "declared_version_differs"}});
                continue;
            }
            dependents[target].push_back(index);
            ++remaining[index];
        }
    }
    std::vector<std::size_t> ready;
    for (std::size_t index = 0; index < remaining.size(); ++index)
        if (remaining[index] == 0) ready.push_back(index);
    for (std::size_t next = 0; next < ready.size(); ++next)
        for (auto dependent : dependents[ready[next]])
            if (--remaining[dependent] == 0) ready.push_back(dependent);
    for (std::size_t index = 0; index < remaining.size(); ++index)
        if (remaining[index] != 0)
            findings.push_back({{"pack_uuid", manifests[index].id}, {"issue", "cycle_or_depends_on_cycle"}});
    return {{"schema_version", 1}, {"packs", manifests.size()}, {"findings", std::move(findings)},
            {"external_module_requirements", std::move(modules)}};
}

#ifdef _WIN32
json optimize_packs(const fs::path &bds, const fs::path &input, const fs::path &workspace) {
    constexpr auto pinned = "d3a63550e2a8c414941cfed0db71460ecf02b5abb62ce63d65eb9a44b6f684dd";
    if (linked(bds) || !fs::is_regular_file(bds) || sha256(bds) != pinned)
        throw std::runtime_error("Pack optimization requires the verified Windows BDS 1.26.70.3 build 53798458");
    const auto executable = fs::canonical(bds);
    const auto files = pack_files(input);
    const auto source = fs::canonical(input);
    const auto root = fs::absolute(workspace).lexically_normal();
    for (auto parent = root.parent_path();; parent = parent.parent_path()) {
        if (fs::exists(parent) && fs::equivalent(parent, source))
            throw std::runtime_error("Choose a workspace outside the source pack directory");
        if (parent == parent.root_path()) break;
    }
    if (!fs::create_directory(root)) throw std::runtime_error("Workspace already exists");
    const auto staged = root / "input";
    fs::create_directory(staged);
    std::vector<fs::path> packs;
    std::set<std::string> identities;
    for (const auto &entry : fs::directory_iterator(input)) {
        if (!entry.is_directory()) throw std::runtime_error("Input must contain only loose pack directories");
        const auto inspection = inspect_pack(entry.path());
        if (fs::exists(entry.path() / "__brarchive") || !identities.insert(inspection.at("pack_id").get<std::string>()).second)
            throw std::runtime_error("Expected loose input packs with unique identities");
        if (!inspection.at("limitations").empty()) throw std::runtime_error("Pack inspection found an unsupported input");
        packs.push_back(entry.path().filename());
    }
    if (packs.empty()) throw std::runtime_error("No input packs");
    std::ranges::sort(packs);
    const auto before = inventory(input);
    for (const auto &file : files) {
        const auto target = staged / file.lexically_relative(input);
        fs::create_directories(target.parent_path());
        if (!fs::copy_file(file, target)) throw std::runtime_error("Could not stage the input files");
    }
    if (inventory(staged) != before) throw std::runtime_error("Staged pack content differs from the source inventory");
    const auto configuration = root / "plan.json";
    const auto output = root / "output";
    {
        std::ofstream plan(configuration, std::ios::binary);
        plan.exceptions(std::ios::failbit | std::ios::badbit);
        plan << json{{"input_directory", utf8(staged)}, {"output_directory", utf8(output)},
                     {"mode", "brarchive"}, {"verbose_logging", false}};
        plan.close();
    }
    bake(executable, root, configuration);
    const auto after = inventory(output);
    if (inventory(input) != before) throw std::runtime_error("Original pack files changed during processing");
    std::vector<fs::path> outputs;
    for (const auto &entry : fs::directory_iterator(output)) {
        if (!entry.is_directory()) throw std::runtime_error("Unexpected file in the baked pack root");
        outputs.push_back(entry.path().filename());
    }
    std::ranges::sort(outputs);
    if (outputs != packs) throw std::runtime_error("Output pack names differ from the selected packs");
    for (const auto &pack : packs) {
        auto original = json::parse(read_bounded(staged / pack / "manifest.json", 1024 * 1024));
        auto optimized = json::parse(read_bounded(output / pack / "manifest.json", 1024 * 1024));
        if (!optimized.at("header").at("pack_optimization_version").is_string())
            throw std::runtime_error("Missing archive version metadata");
        optimized.at("header").erase("pack_optimization_version");
        const auto archives = output / pack / "__brarchive";
        if (original != optimized || !fs::is_directory(archives) || pack_files(archives).empty())
            throw std::runtime_error("Output failed identity or archive validation");
    }
    return {{"schema_version", 1}, {"bds_sha256", pinned}, {"minimum_client", "1.26.40"},
            {"original_unchanged", true}, {"original_files", before}, {"optimized_files", after}};
}
#endif
} // namespace eo
