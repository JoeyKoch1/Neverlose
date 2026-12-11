// ============================================================================
//  sig_check - validates imgui-forge signatures against the live cs2.exe
//
//  Build: cl /std:c++20 /O2 /EHsc /MT main.cpp /Fe:sig_check.exe /link advapi32.lib
//  Run:   sig_check.exe [cs2.exe]
//
//  Scans only executable/readable PE sections of each module, exactly like
//  process_session::scan_code_signature, and reports match counts plus the
//  RIP-relative target of the first hit.
// ============================================================================

#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

struct module_t
{
    std::string name;
    uintptr_t   base = 0;
    size_t      size = 0;
};

struct section_t
{
    uintptr_t begin = 0;
    size_t    size = 0;
};

struct pattern_def
{
    const char* name;
    const char* module;
    const char* sig;
    int         disp_off;  // -1 = no rip resolve
    int         instr_len;
};

#define P(n, m, s) { n, m, s, -1, 0 }
#define PR(n, m, s, d, l) { n, m, s, d, l }

// ---------------------------------------------------------------------------
//  imgui-forge pattern table
// ---------------------------------------------------------------------------
static const pattern_def g_patterns[] =
{
    // -- client.dll: core globals -------------------------------------------
    PR("CSGO_INPUT",                 "client.dll", "48 89 05 ? ? ? ? 0F 57 C0 0F 11 05", 3, 7),
    PR("ENTITY_LIST",                "client.dll", "48 89 0D ? ? ? ? E9 ? ? ? ? CC", 3, 7),
    PR("LOCAL_PLAYER_CONTROLLER",    "client.dll", "48 8B 05 ? ? ? ? 41 89 BE", 3, 7),
    PR("GLOBAL_VARS",                "client.dll", "48 89 15 ? ? ? ? 48 89 42", 3, 7),
    PR("VIEW_MATRIX",                "client.dll", "48 8D 0D ? ? ? ? 48 C1 E0 06", 3, 7),
    PR("AUTO_ACCEPT",                "client.dll", "48 89 05 ? ? ? ? E8 ? ? ? ? 48 85 DB", 3, 7),

    // -- client.dll: HUD / Panorama -----------------------------------------
    PR("HUD_DIRECTORY",              "client.dll", "40 53 48 83 EC 20 48 8B 05 ? ? ? ? 48 8B D9 48 85 C0 74 ? 48 89 5C 24 ? 48 8D 88 58 02 00 00", 9, 13),

    // -- client.dll: compatibility ------------------------------------------
    P ("SHOT_PUNCH",                 "client.dll", "F2 0F 10 4C 24 ? 8B 44 24 ? F2 0F 11 4F 2C 89 47 34 F2 0F 11 8E ? ? ? ? 89 86 ? ? ? ?"),
    PR("SPREAD_MAP_V2",              "client.dll", "48 8D 0D ? ? ? ? 45 03 CC E8 ? ? ? ? EB ? 41 0F 28 CA", 3, 7),
    PR("SPREAD_MAP_V1",              "client.dll", "48 8D 0D ? ? ? ? 48 8D 44 24 30 0F B7 D6 48 89 44 24 20 45 0F AF CD 45 03 CC E8", 3, 7),
    P ("RADAR_TRANSFORM",            "client.dll", "84 C0 74 0A F3 0F 10 81 ? ? ? ? EB 10 F3 0F 10 81 ? ? ? ? F3 0F 5E 81 ? ? ? ? F3 44 0F 10 B2 ? ? ? ? 0F 57 FF F3 44 0F 10 B9 ? ? ? ? F3 44 0F 5C B1 ? ? ? ?"),

    // -- client.dll: usercmd ------------------------------------------------
    PR("CMD_RING",                   "client.dll", "4C 8B 35 ?? ?? ?? ?? 4C 63 F8", 3, 7),
    PR("INPUT_FUNCTION",             "client.dll", "FF FF FF FF 48 8D 05 ? ? ? ? 48 89 0D ? ? ? ?", 7, 11),
    P ("USERCMD_GET_BASE",           "client.dll", "48 83 EC 28 E8 ? ? ? ? 8B 80 10 59 00 00"),
    P ("USERCMD_GET_CMD",            "client.dll", "40 53 48 83 EC 20 8B DA E8 ? ? ? ? 4C 8B C0"),
    P ("USERCMD_GET_ANGLES",         "client.dll", "8B 0D ? ? ? ? 8B D3 E8 ? ? ? ? F2 0F 10 00"),
    P ("USERCMD_SET_ANGLES",         "client.dll", "85 D2 75 ? 48 63 81"),
    P ("USERCMD_STRING_COPY",        "client.dll", "E8 ? ? ? ? 0F 10 45 88"),
    P ("USERCMD_SERIALIZE_CRC",      "client.dll", "48 89 5C 24 ? 55 56 57 48 83 EC 30 49 8B C0 48 8B FA 48 8B F1 48 8B 09 F6 C1 03"),
    P ("USERCMD_STEP_ALLOC",         "client.dll", "48 8B 54 CA 08 8D 41 01 89 47 08 EB 16 48 8B 0F E8 ? ? ? ? 48 8B D0 48 8B CF"),
    P ("USERCMD_FIELD_PUSH",         "client.dll", "E8 ? ? ? ? 4C 8B D0 45 8B 4A 10"),

    // -- client.dll: skins --------------------------------------------------
    P ("SKIN_ECON_UPDATE",           "client.dll", "48 89 5C 24 08 57 48 83 EC 20 8B DA 48 8B F9 E8 ? ? ? ? F6 C3 01 74 ? 48 8B CF E8 ? ? ? ? C6 87"),
    P ("SKIN_MESH_GROUP",            "client.dll", "48 89 5C 24 ? 48 89 74 24 ? 57 48 83 EC ? 48 8D 99 ? ? ? ? 48 8B 71"),
    P ("SKIN_COMPOSITE",             "client.dll", "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 20 44 0F B6 F2 48 8B F9"),
    P ("SKIN_UPDATE",                "client.dll", "40 55 56 41 57 48 8D 6C 24 ? 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 44 0F B6 FA 48 8B F1"),
    P ("SKIN_UPDATE_FALLBACK",       "client.dll", "48 8D 8B ? ? 00 00 B2 01 E8 ? ? ? ? 33 D2 48 8B CB E8"),
    P ("SKIN_UPDATE_SUBCLASS",       "client.dll", "40 53 48 83 EC 20 48 8B D9 E8 ? ? ? ? 48 83 BB 88 03 00 00 00"),
    P ("SKIN_MODEL_PATH",            "client.dll", "48 89 5C 24 10 56 48 83 EC 20 48 8B 1D ? ? ? ?"),
    P ("SKIN_SET_MODEL_SITE",        "client.dll", "48 8D 15 ? ? ? ? 48 8B CB E8 ? ? ? ? 48 8B D7 48 8B CB"),
    P ("SKIN_INVALIDATE",            "client.dll", "48 89 5C 24 ? 48 89 74 24 ? 57 48 83 EC 20 48 8D B9 ? ? ? ? 48 8B F1"),
    P ("SKIN_SET_ATTRIBUTE",         "client.dll", "40 53 48 83 EC 20 48 8B D9 48 81 C1 08 02 00 00"),
    P ("SKIN_BODYGROUP",             "client.dll", "85 D2 0F 88 ? ? ? ? 55 56 57"),
    P ("SKIN_ITEM_SYSTEM",           "client.dll", "48 83 EC 28 48 8B 05 ? ? ? ? 48 85 C0 0F 85 81"),
    P ("SKIN_OWNER_SITE",            "client.dll", "48 8D 8B ? ? 00 00 B2 01 E8"),

    // -- client.dll: simulation ---------------------------------------------
    P ("BOMB_RUNTIME",               "client.dll", "48 8B D0 48 8D 0D ? ? ? ? E8 ? ? ? ? 33 D2 48 8D 4C 24 ?"),
    P ("COLLISION_SURFACE_LOAD",     "client.dll", "48 8B 1D ? ? ? ? 33 FF 48 85 DB 74 ? 8B 43 34 89 7B 20 A9 00 00 00 C0"),
    P ("COLLISION_SURFACE_GETTER",   "client.dll", "48 63 41 ? 48 8B 0D ? ? ? ? 48 C1 E0 05 48 03 41 28"),
    P ("COLLISION_WORLD_ANCHOR",     "client.dll", "E8 ? ? ? ? C7 87 ? ? ? ? ? ? ? ? 48 8D 54 24 ? 48 8B CF"),

    // -- client.dll: world hooks --------------------------------------------
    P ("WORLD_INIT_PATH",            "client.dll", "48 89 5C 24 ? 57 48 83 EC ? 8B 41 ? 48 8D 79"),
    P ("WORLD_CREATE_EFFECT",        "client.dll", "4C 8B DC 53 48 81 EC 90 00 00 00 F2 0F 10 05"),
    P ("WORLD_CONTROL_POINT",        "client.dll", "48 83 EC 58 F3 41 0F 10 51 04 F3 41 0F 10 09 F3 41 0F 10 59 08"),
    P ("WORLD_TRANSFORM",            "client.dll", "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 48 83 EC 40 48 8B F9 49 8B E9"),
    P ("WORLD_DESTROY",              "client.dll", "83 FA FF 0F 84 ? ? ? ? 41 54"),
    PR("WORLD_MANAGER_GLOBAL",       "client.dll", "48 8B 35 ? ? ? ? 44 89 6C 24 ?", 3, 7),
    PR("WORLD_RULES_GLOBAL",         "client.dll", "48 8B 0D ? ? ? ? 4C 89 70 10", 3, 7),
    P ("WORLD_SHADER_INT",           "client.dll", "48 89 6C 24 ? 48 89 74 24 ? 57 48 83 EC 20 66 0F 6E CA 41 8B F0"),
    PR("WORLD_OVERRIDE_VIEW_SITE",   "client.dll", "A8 00 00 00 48 8D 05 ? ? ? ? 4C 89 74 24 20", 7, 11),
    P ("WORLD_FRAME_STAGE",          "client.dll", "48 89 5C 24 18 48 89 6C 24 20 57 48 83 EC 40 48 8B F9"),
    P ("WORLD_FOG",                  "client.dll", "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 48 89 4C 24 ? 57 41 54 41 55 41 56 41 57 48 83 EC 20 48 63 02"),
    P ("WORLD_SHADER_CALL",          "client.dll", "E8 ? ? ? ? 0F B6 43 25"),
    P ("WORLD_SHADER_SITE",          "client.dll", "BA 63 FF 01 4B 49 8B CF 0F 10 00 0F 29 44 24 30 E8"),

    // -- scenesystem.dll ----------------------------------------------------
    PR("LIGHT_QUEUE",                "scenesystem.dll", "48 8B 05 ? ? ? ? 48 C1 E1 04", 3, 7),
    P ("WORLD_SKYBOX",               "scenesystem.dll", "45 85 C9 0F 8E ? ? ? ? 4C 8B DC"),
    P ("WORLD_LIGHT_CALL",           "scenesystem.dll", "E8 ? ? ? ? 44 0F 28 5C 24 60"),
    PR("WORLD_SCENE_OBJECT",         "scenesystem.dll", "48 8D 05 ? ? ? ? 48 89 07 48 8B 7C 24 48", 3, 7),
    P ("WORLD_SCENE_ARRAY",          "scenesystem.dll", "48 8B C4 48 89 50 ? 48 89 48 ? 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 ? ? ? ? 48 81 EC ? ? ? ? 0F 29 70 ?"),

    // -- schemasystem.dll ---------------------------------------------------
    PR("SCHEMA_SYSTEM",              "schemasystem.dll", "4C 8D 35 ? ? ? ? 0F 28 45", 3, 7),

    // -- other modules ------------------------------------------------------
    P ("RESOURCE_PRECACHE",          "resourcesystem.dll", "40 53 55 57 48 81 EC 80 00 00 00"),
    P ("FS_CLOSE_CALL",              "filesystem_stdio.dll", "E8 ? ? ? ? FF D3 4C 8B A4 24 98 00 00 00"),
    P ("FS_CLOSE_SITE",              "filesystem_stdio.dll", "48 8D 8F 20 FF FF FF 8B D5 E8 ? ? ? ? FF D3"),
    PR("FS_SERVICE_READ",            "filesystem_stdio.dll", "00 48 89 07 48 8D 05 ? ? ? ? 48 89 87 E0 00 00 00", 7, 11),
    P ("TIER0_SET_TYPE",             "tier0.dll", "40 53 48 83 EC 30 80 FA 06 0F B6 C2 41 B9 16"),
    P ("TIER0_DESTROY",              "tier0.dll", "40 57 41 57 48 83 EC 38 4C 8B 01 44 8B FA 49 8B C0 48 8B F9 48 C1 E8 02"),
    P ("MATERIAL_CREATE",            "materialsystem2.dll", "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 48 89 7C 24 ? 41 56 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 8B F2"),
};

static std::string narrow(const wchar_t* text)
{
    if (!text || !*text)
        return {};
    const int size = WideCharToMultiByte(CP_ACP, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
        return {};
    std::string result(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_ACP, 0, text, -1, result.data(), size, nullptr, nullptr);
    return result;
}

static DWORD find_process(const char* name)
{
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);

    DWORD pid = 0;
    if (Process32FirstW(snapshot, &entry))
    {
        do
        {
            if (_stricmp(narrow(entry.szExeFile).c_str(), name) == 0)
            {
                pid = entry.th32ProcessID;
                break;
            }
        }
        while (Process32NextW(snapshot, &entry));
    }

    CloseHandle(snapshot);
    return pid;
}

static std::vector<module_t> list_modules(DWORD pid)
{
    std::vector<module_t> result;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snapshot == INVALID_HANDLE_VALUE)
        return result;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);

    if (Module32FirstW(snapshot, &entry))
    {
        do
        {
            module_t m;
            m.name = narrow(entry.szModule);
            m.base = reinterpret_cast<uintptr_t>(entry.modBaseAddr);
            m.size = entry.modBaseSize;
            result.push_back(std::move(m));
        }
        while (Module32NextW(snapshot, &entry));
    }

    CloseHandle(snapshot);
    return result;
}

static bool rpm(HANDLE process, uintptr_t address, void* buffer, size_t size)
{
    SIZE_T got = 0;
    return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address), buffer, size, &got) && got == size;
}

template <typename T>
static bool read_value(HANDLE process, uintptr_t address, T& value)
{
    return rpm(process, address, &value, sizeof(T));
}

struct sig_t
{
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
};

static sig_t parse_sig(const char* text)
{
    sig_t sig;
    const char* p = text;
    while (*p)
    {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (!*p)
            break;

        if (*p == '?')
        {
            ++p;
            if (*p == '?')
                ++p;
            sig.bytes.push_back(0);
            sig.mask.push_back(0);
            continue;
        }

        char* end = nullptr;
        const unsigned long value = std::strtoul(p, &end, 16);
        if (end == p)
            return sig_t{};
        sig.bytes.push_back(static_cast<uint8_t>(value));
        sig.mask.push_back(0xFF);
        p = end;
    }
    return sig;
}

static const module_t* find_module(const std::vector<module_t>& modules, const char* name)
{
    for (const module_t& m : modules)
    {
        if (_stricmp(m.name.c_str(), name) == 0)
            return &m;
    }
    return nullptr;
}

static std::string module_of(const std::vector<module_t>& modules, uintptr_t address, uintptr_t& rva)
{
    for (const module_t& m : modules)
    {
        if (address >= m.base && address < m.base + m.size)
        {
            rva = address - m.base;
            return m.name;
        }
    }
    rva = 0;
    return {};
}

static std::vector<section_t> executable_sections(HANDLE process, const module_t& module)
{
    std::vector<section_t> sections;

    IMAGE_DOS_HEADER dos{};
    if (!read_value(process, module.base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE)
        return sections;

    IMAGE_NT_HEADERS64 nt{};
    if (!read_value(process, module.base + static_cast<uintptr_t>(dos.e_lfanew), nt) ||
        nt.Signature != IMAGE_NT_SIGNATURE)
        return sections;

    const uintptr_t section_table = module.base + static_cast<uintptr_t>(dos.e_lfanew) +
        offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;

    for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i)
    {
        IMAGE_SECTION_HEADER header{};
        if (!read_value(process, section_table + i * sizeof(header), header))
            break;
        if (!(header.Characteristics & IMAGE_SCN_MEM_EXECUTE) ||
            !(header.Characteristics & IMAGE_SCN_MEM_READ))
            continue;

        section_t s;
        s.begin = module.base + header.VirtualAddress;
        s.size = header.Misc.VirtualSize ? header.Misc.VirtualSize : header.SizeOfRawData;
        if (s.size)
            sections.push_back(s);
    }

    return sections;
}

int main(int argc, char** argv)
{
    const char* process_name = argc > 1 ? argv[1] : "cs2.exe";

    const DWORD pid = find_process(process_name);
    if (!pid)
    {
        std::printf("[!] process '%s' is not running\n", process_name);
        return 1;
    }

    HANDLE process = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!process)
    {
        std::printf("[!] OpenProcess failed (%lu)\n", GetLastError());
        return 1;
    }

    const std::vector<module_t> modules = list_modules(pid);
    std::printf("[*] pid %lu, modules=%zu\n", pid, modules.size());

    std::vector<std::string> missing;
    std::vector<std::string> multiple;
    std::size_t found = 0;
    std::size_t unique = 0;
    std::size_t skipped = 0;
    std::unordered_map<std::string, uintptr_t> resolved;
    std::unordered_map<std::string, std::vector<uintptr_t>> hit_map;

    for (const pattern_def& def : g_patterns)
    {
        const module_t* module = find_module(modules, def.module);
        if (!module)
        {
            std::printf("%-28s %-22s MODULE NOT LOADED\n", def.name, def.module);
            ++skipped;
            missing.push_back(def.name);
            continue;
        }

        const sig_t sig = parse_sig(def.sig);
        const std::vector<section_t> sections = executable_sections(process, *module);

        std::size_t matches = 0;
        uintptr_t first = 0;
        std::vector<uintptr_t> hits;

        for (const section_t& section : sections)
        {
            std::vector<uint8_t> buffer(section.size);
            if (!rpm(process, section.begin, buffer.data(), buffer.size()))
                continue;

            if (buffer.size() < sig.bytes.size())
                continue;

            for (std::size_t i = 0; i + sig.bytes.size() <= buffer.size(); ++i)
            {
                bool ok = true;
                for (std::size_t k = 0; k < sig.bytes.size(); ++k)
                {
                    if (sig.mask[k] && buffer[i + k] != sig.bytes[k])
                    {
                        ok = false;
                        break;
                    }
                }
                if (!ok)
                    continue;

                if (!first)
                    first = section.begin + i;
                if (hits.size() < 4)
                    hits.push_back(section.begin + i);
                ++matches;
            }
        }

        std::printf("%-28s %-22s matches=%-3zu", def.name, def.module, matches);

        if (first)
        {
            std::printf(" rva=+0x%llX", static_cast<unsigned long long>(first - module->base));

            if (def.disp_off >= 0 && first + def.disp_off + 4 <= first + def.instr_len + 4)
            {
                int32_t disp = 0;
                if (read_value(process, first + def.disp_off, disp))
                {
                    const uintptr_t target = first + def.instr_len + static_cast<intptr_t>(disp);
                    uintptr_t target_rva = 0;
                    const std::string owner = module_of(modules, target, target_rva);
                    if (!owner.empty())
                        std::printf("  rip=%s+0x%llX", owner.c_str(),
                            static_cast<unsigned long long>(target_rva));
                    else
                        std::printf("  rip=0x%llX", static_cast<unsigned long long>(target));

                    resolved[def.name] = target;
                }
            }
        }

        std::printf("\n");

        hit_map[def.name] = hits;

        if (matches > 1)
        {
            std::printf("    all:");
            for (uintptr_t hit : hits)
                std::printf(" +0x%llX", static_cast<unsigned long long>(hit - module->base));
            std::printf("\n");
        }

        if (matches == 0)
        {
            missing.push_back(def.name);
        }
        else
        {
            ++found;
            if (matches == 1)
                ++unique;
            else
                multiple.push_back(def.name);
        }
    }

    // -----------------------------------------------------------------------
    //  structural offsets that are not covered by signatures
    // -----------------------------------------------------------------------
    std::printf("\n[*] structural checks\n");

    if (const auto it = resolved.find("SCHEMA_SYSTEM"); it != resolved.end())
    {
        const uintptr_t system = it->second;

        int32_t registrations = 0;
        int32_t scope_count = 0;
        int32_t scope_reserved = 0;
        uintptr_t scope_data = 0;
        read_value(process, system + 0x280, registrations);
        read_value(process, system + 0x190, scope_count);
        read_value(process, system + 0x194, scope_reserved);
        read_value(process, system + 0x198, scope_data);

        const bool ok = registrations > 0 && scope_count > 0 && scope_count <= 256 &&
            scope_data >= 0x10000 && scope_data < 0x0000800000000000ull;

        std::printf("    schema registrations@+0x280=%d scopes@+0x190: count=%d data=0x%llX %s\n",
            registrations, scope_count, static_cast<unsigned long long>(scope_data),
            ok ? "OK" : "BROKEN");

        if (ok)
        {
            std::vector<uintptr_t> scopes(static_cast<std::size_t>(scope_count));
            if (rpm(process, scope_data, scopes.data(), scopes.size() * sizeof(uintptr_t)))
            {
                int client_scopes = 0;
                for (uintptr_t scope : scopes)
                {
                    if (scope < 0x10000 || scope >= 0x0000800000000000ull)
                        continue;
                    char name[64]{};
                    if (rpm(process, scope + 0x8, name, sizeof(name) - 1))
                    {
                        name[sizeof(name) - 1] = '\0';
                        if (_stricmp(name, "client.dll") == 0)
                            ++client_scopes;
                    }
                }
                std::printf("    schema client scopes@+0x8=%d %s\n",
                    client_scopes, client_scopes > 0 ? "OK" : "BROKEN");
            }
        }
    }

    if (const auto it = resolved.find("HUD_DIRECTORY"); it != resolved.end())
    {
        uintptr_t root = 0;
        read_value(process, it->second, root);

        int32_t count = 0;
        uintptr_t data = 0;
        if (root >= 0x10000)
        {
            // compatibility.cpp: capacity at header+12, data at header+16
            read_value(process, root + 0x258 + 0x0C, count);
            read_value(process, root + 0x258 + 0x10, data);
        }

        const bool ok = root >= 0x10000 && data >= 0x10000 &&
            count > 0 && count <= 1024;
        std::printf("    hud root=0x%llX entries@+0x258: count=%d data=0x%llX %s\n",
            static_cast<unsigned long long>(root), count,
            static_cast<unsigned long long>(data), ok ? "OK" : "BROKEN");
    }

    // ambiguous matches: show which hit the cheat would actually use
    if (const auto it = hit_map.find("SKIN_OWNER_SITE"); it != hit_map.end())
    {
        const module_t* client = find_module(modules, "client.dll");
        uintptr_t composite = 0;
        if (const auto c = hit_map.find("SKIN_COMPOSITE"); c != hit_map.end() && !c->second.empty())
            composite = c->second.front();

        std::printf("    SKIN_OWNER_SITE candidates (composite=+0x%llX):\n",
            static_cast<unsigned long long>(composite && client ? composite - client->base : 0));

        for (uintptr_t site : it->second)
        {
            int32_t owner = 0;
            int32_t rel = 0;
            read_value(process, site + 3, owner);
            read_value(process, site + 10, rel);
            const uintptr_t target = site + 14 + static_cast<intptr_t>(rel);
            std::printf("      +0x%llX owner=0x%X call=+0x%llX%s%s\n",
                static_cast<unsigned long long>(client ? site - client->base : site),
                static_cast<unsigned>(owner),
                static_cast<unsigned long long>(client ? target - client->base : target),
                target == composite ? " MATCHES-COMPOSITE" : "",
                owner > 0x400 && owner < 0x1000 ? " owner-ok" : " owner-BAD");
        }
    }

    if (const auto it = hit_map.find("COLLISION_SURFACE_LOAD"); it != hit_map.end())
    {
        const module_t* client = find_module(modules, "client.dll");
        std::printf("    COLLISION_SURFACE_LOAD candidates:\n");
        for (uintptr_t site : it->second)
        {
            int32_t rel = 0;
            read_value(process, site + 3, rel);
            const uintptr_t global = site + 7 + static_cast<intptr_t>(rel);
            uintptr_t manager = 0;
            read_value(process, global, manager);
            int32_t count = 0;
            uintptr_t array = 0;
            if (manager)
            {
                read_value(process, manager + 0x20, count);
                read_value(process, manager + 0x28, array);
            }
            std::printf("      +0x%llX manager=0x%llX count=%d array=0x%llX%s\n",
                static_cast<unsigned long long>(client ? site - client->base : site),
                static_cast<unsigned long long>(manager), count,
                static_cast<unsigned long long>(array),
                (count > 0 && count <= 4096 && array >= 0x10000) ? " PLAUSIBLE" : " rejected");
        }
    }

    std::printf("\n[summary] total=%zu found=%zu unique=%zu missing=%zu multiple=%zu skipped=%zu\n",
        static_cast<std::size_t>(sizeof(g_patterns) / sizeof(g_patterns[0])),
        found, unique, missing.size(), multiple.size(), skipped);

    if (!missing.empty())
    {
        std::printf("[missing]");
        for (const std::string& name : missing)
            std::printf(" %s", name.c_str());
        std::printf("\n");
    }

    if (!multiple.empty())
    {
        std::printf("[multiple]");
        for (const std::string& name : multiple)
            std::printf(" %s", name.c_str());
        std::printf("\n");
    }

    CloseHandle(process);
    return 0;
}