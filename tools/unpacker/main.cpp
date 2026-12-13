// Kitsune X-Ray Unpacker — распаковщик архивов S.T.A.L.K.E.R. (.db / .xdb: ТЧ, ЧН, ЗП, OGSR)
//
//   kxr_unpack.exe                         — всё из папки, где лежит exe (или из текущей), в <папка>\_unpacked\gamedata
//   kxr_unpack.exe --src "E:\Games\..." --out "F:\res" textures\ui\* config\*
//   kxr_unpack.exe --list textures\wpn\*   — только показать, что есть
//
// Порядок архивов как у движка: по алфавиту, затем папка mods; файл из более позднего архива заменяет ранний.
#include "stdafx.h"
#include "trivial_encryptor.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define FSEEK _fseeki64
#define FTELL _ftelli64
#else
#define FSEEK fseeko
#define FTELL ftello
#endif

namespace fs = std::filesystem;
bool _decompressLZ(u8** dest, size_t* dest_sz, void* src, size_t src_sz, size_t total_size);
#include "lzo/lzo1x.h"

// ------------------------------------------------------------------ текст
static std::u16string cp1251(const std::string& s)
{
    static const char16_t hi[64] = {
        0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
        0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0020, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
        0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
        0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};
    std::u16string r;
    for (unsigned char c : s)
        r += c < 0x80 ? char16_t(c) : c >= 0xC0 ? char16_t(0x0410 + (c - 0xC0)) : hi[c - 0x80];
    return r;
}

static std::string lower(std::string s)
{
    for (auto& c : s)
    {
        unsigned char u = (unsigned char)c;
        if (u >= 'A' && u <= 'Z') c = char(u + 32);
        else if (u >= 0xC0 && u <= 0xDF) c = char(u + 32); // А-Я cp1251
        else if (u == '/') c = '\\';
    }
    return s;
}

static bool wild(const char* p, const char* s)
{
    while (*p)
    {
        if (*p == '*')
        {
            while (*p == '*') ++p;
            if (!*p) return true;
            for (; *s; ++s)
                if (wild(p, s)) return true;
            return false;
        }
        if (!*s || (*p != '?' && *p != *s)) return false;
        ++p, ++s;
    }
    return !*s;
}

static void say(const std::string& utf8) { fputs(utf8.c_str(), stdout); fflush(stdout); }

static std::string utf8(const fs::path& p)
{
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

static std::string mb(double bytes)
{
    char b[64];
    if (bytes > 1024.0 * 1024 * 1024) snprintf(b, sizeof b, "%.2f ГБ", bytes / (1024.0 * 1024 * 1024));
    else snprintf(b, sizeof b, "%.1f МБ", bytes / (1024.0 * 1024));
    return b;
}

// ------------------------------------------------------------------ архив
struct Entry
{
    std::string name; // cp1251, как в архиве
    u32 real = 0, comp = 0, ptr = 0;
    int arc = 0;
};

struct Archive
{
    fs::path path;
    u64 size = 0;
    std::vector<Entry> files;
};

static FILE* open_r(const fs::path& p)
{
#ifdef _WIN32
    return _wfopen(p.wstring().c_str(), L"rb");
#else
    return fopen(p.c_str(), "rb");
#endif
}

static bool read_table(Archive& A, std::string& err)
{
    FILE* f = open_r(A.path);
    if (!f) { err = "не открывается"; return false; }
    FSEEK(f, 0, SEEK_END);
    A.size = (u64)FTELL(f);
    FSEEK(f, 0, SEEK_SET);
    std::vector<u8> hdr;
    for (;;)
    {
        u32 t = 0, s = 0;
        if (fread(&t, 4, 1, f) != 1 || fread(&s, 4, 1, f) != 1) { err = "нет таблицы файлов"; fclose(f); return false; }
        if ((t & 0x7fffffff) != 1) { FSEEK(f, (long long)s, SEEK_CUR); continue; }
        std::vector<u8> raw(s);
        if (fread(raw.data(), 1, s, f) != s) { err = "архив обрезан"; fclose(f); return false; }
        fclose(f);
        if (!(t & 0x80000000)) { hdr = raw; break; }
        const bool xdb = lower(utf8(A.path.filename())).find(".xdb") != std::string::npos;
        u8* out = nullptr; size_t os = 0;
        std::vector<u8> d = raw;
        bool ok = false;
        if (!xdb)
        {
            g_trivial_encryptor.decode(d.data(), s, d.data());
            ok = _decompressLZ(&out, &os, d.data(), s, (size_t)A.size);
            if (!ok)
            {
                d = raw;
                g_trivial_encryptor.decode(d.data(), s, d.data(), trivial_encryptor::key_flag::russian);
                ok = _decompressLZ(&out, &os, d.data(), s, (size_t)A.size);
            }
        }
        if (!ok) { d = raw; ok = _decompressLZ(&out, &os, d.data(), s, (size_t)A.size); }
        if (!ok) { err = "таблица файлов не распаковывается"; return false; }
        hdr.assign(out, out + os);
        free(out);
        break;
    }
    size_t p = 0;
    while (p + 2 <= hdr.size())
    {
        u16 bs = *(u16*)&hdr[p];
        p += 2;
        if (bs < 16 || p + bs > hdr.size()) break;
        const u8* b = &hdr[p];
        Entry e;
        e.real = *(u32*)(b + 0);
        e.comp = *(u32*)(b + 4);
        e.name.assign((const char*)b + 12, bs - 16);
        e.ptr = *(u32*)(b + bs - 4);
        p += bs;
        A.files.push_back(e);
    }
    return true;
}


// ------------------------------------------------------------------ упаковка (--pack): сборка .xdb для mods_kxr
struct Src { std::map<std::string, Entry>* files; std::vector<Archive>* arcs; std::vector<FILE*>* fh; };

static bool load_entry(Src& S, const Entry& e, std::vector<u8>& out)
{
    FILE*& f = (*S.fh)[e.arc];
    if (!f) f = open_r((*S.arcs)[e.arc].path);
    if (!f) return false;
    std::vector<u8> buf(e.comp);
    FSEEK(f, (long long)e.ptr, SEEK_SET);
    if (e.comp && fread(buf.data(), 1, e.comp, f) != e.comp) return false;
    if (e.real == e.comp) { out.swap(buf); return true; }
    out.resize(e.real + 64);
    lzo_uint dl = e.real;
    if (lzo1x_decompress_safe(buf.data(), e.comp, out.data(), &dl, nullptr) != LZO_E_OK || dl != e.real) return false;
    out.resize(e.real);
    return true;
}

// OGF: текстуры (chunk 2), ссылки на анимации (19, 24), дети (9) и LOD (23)
static void ogf_scan(const u8* d, size_t n, std::vector<std::string>& tex, std::vector<std::string>& omf, std::vector<std::string>& ogf, int depth = 0)
{
    size_t p = 0;
    while (p + 8 <= n)
    {
        u32 id = *(u32*)(d + p), sz = *(u32*)(d + p + 4);
        p += 8;
        if (p + sz > n) break;
        const u8* c = d + p;
        id &= 0x7fffffff;
        if (id == 2)
        {
            std::string a((const char*)c, strnlen((const char*)c, sz));
            size_t q = 0;
            while (q <= a.size())
            {
                size_t k = a.find(',', q);
                std::string t = a.substr(q, k == std::string::npos ? std::string::npos : k - q);
                while (!t.empty() && t[0] == ' ') t.erase(0, 1);
                if (!t.empty()) tex.push_back(t);
                if (k == std::string::npos) break;
                q = k + 1;
            }
        }
        else if (id == 19)
        {
            std::string a((const char*)c, strnlen((const char*)c, sz));
            size_t q = 0;
            while (q <= a.size())
            {
                size_t k = a.find(',', q);
                std::string t = a.substr(q, k == std::string::npos ? std::string::npos : k - q);
                while (!t.empty() && t[0] == ' ') t.erase(0, 1);
                if (!t.empty()) omf.push_back(t);
                if (k == std::string::npos) break;
                q = k + 1;
            }
        }
        else if (id == 24 && sz >= 4)
        {
            u32 cnt = *(u32*)c;
            size_t q = 4;
            for (u32 i = 0; i < cnt && q < sz; i++)
            {
                size_t l = strnlen((const char*)c + q, sz - q);
                omf.push_back(std::string((const char*)c + q, l));
                q += l + 1;
            }
        }
        else if (id == 23)
        {
            std::string a((const char*)c, strnlen((const char*)c, sz));
            while (!a.empty() && (a.back() == '\r' || a.back() == '\n')) a.pop_back();
            if (!a.empty()) ogf.push_back(a);
        }
        else if (id == 9 && depth < 4)
        {
            size_t q = 0;
            while (q + 8 <= sz)
            {
                u32 csz = *(u32*)(c + q + 4);
                if (q + 8 + csz > sz) break;
                ogf_scan(c + q + 8, csz, tex, omf, ogf, depth + 1);
                q += 8 + csz;
            }
        }
        p += sz;
    }
}

// строки вида "wpn\\wpn_ak74_bump" внутри .thm
static void thm_scan(const u8* d, size_t n, std::vector<std::string>& tex)
{
    std::string cur;
    for (size_t i = 0; i <= n; i++)
    {
        char ch = i < n ? (char)d[i] : 0;
        if (ch >= 0x20 && ch < 0x7f) cur += ch;
        else
        {
            if (cur.size() > 3 && cur.find('\\') != std::string::npos && cur.find(' ') == std::string::npos) tex.push_back(cur);
            cur.clear();
        }
    }
}

struct PackItem { std::string dst; const Entry* e; };

static int do_pack(Src& S, const fs::path& manifest, const fs::path& outp)
{
    FILE* mf = open_r(manifest);
    if (!mf) { say("Не открывается список: " + utf8(manifest) + "\n"); return 1; }
    std::vector<std::string> inc, exc;
    std::vector<std::pair<std::string, std::string>> ren;
    bool deps = false;
    char line[2048];
    while (fgets(line, sizeof line, mf))
    {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        if (l.empty() || l[0] == '#' || l[0] == ';') continue;
        std::string v = lower(l.substr(1));
        while (!v.empty() && v[0] == ' ') v.erase(0, 1);
        if (l[0] == '+') inc.push_back(v);
        else if (l[0] == '-') exc.push_back(v);
        else if (l[0] == '@' && v == "deps") deps = true;
        else if (l[0] == '=')
        {
            auto sp = v.find(' ');
            if (sp != std::string::npos) ren.push_back({v.substr(0, sp), v.substr(sp + 1)});
        }
    }
    fclose(mf);

    auto excluded = [&](const std::string& k) { for (auto& m : exc) if (wild(m.c_str(), k.c_str())) return true; return false; };
    std::map<std::string, PackItem> sel;
    std::vector<std::string> queue;
    auto add = [&](const std::string& k, const std::string& dst) {
        if (excluded(k) || sel.count(dst)) return;
        auto it = S.files->find(k);
        if (it == S.files->end()) return;
        sel[dst] = {dst, &it->second};
        queue.push_back(k);
    };
    for (auto& kv : *S.files)
        for (auto& m : inc) if (wild(m.c_str(), kv.first.c_str())) { add(kv.first, kv.first); break; }
    for (auto& r : ren) { auto it = S.files->find(r.first); if (it != S.files->end()) sel[r.second] = {r.second, &it->second}; }

    size_t missing_deps = 0;
    if (deps)
    {
        std::vector<u8> data;
        for (size_t qi = 0; qi < queue.size(); qi++)
        {
            std::string k = queue[qi];
            auto ext = k.size() > 4 ? k.substr(k.size() - 4) : "";
            if (ext != ".ogf" && ext != ".thm") continue;
            const Entry& e = S.files->at(k);
            if (!load_entry(S, e, data)) continue;
            std::vector<std::string> tex, omf, ogf;
            if (ext == ".ogf") ogf_scan(data.data(), data.size(), tex, omf, ogf);
            else thm_scan(data.data(), data.size(), tex);
            for (auto t : tex)
            {
                t = lower(t);
                std::string base = "textures\\" + t;
                for (const char* sfx : {".dds", ".thm", "_bump.dds", "_bump#.dds", "_bump.thm"})
                {
                    std::string kk = base + sfx;
                    if (S.files->count(kk)) add(kk, kk);
                    else if (std::string(sfx) == ".dds") missing_deps++;
                }
            }
            for (auto m : omf) { m = "meshes\\" + lower(m) + ".omf"; if (S.files->count(m)) add(m, m); else missing_deps++; }
            for (auto o : ogf) { o = "meshes\\" + lower(o) + ".ogf"; if (S.files->count(o)) add(o, o); }
        }
    }

    double total = 0;
    for (auto& kv : sel) total += kv.second.e->real;
    say("В архив: файлов " + std::to_string(sel.size()) + " (" + mb(total) + ")" + (deps ? ", зависимостей не найдено в архивах: " + std::to_string(missing_deps) : std::string()) + "\n");

    // запись: части по ~1.5 ГБ
    const u64 LIMIT = 1500ull * 1024 * 1024;
    std::vector<PackItem> items;
    for (auto& kv : sel) items.push_back(kv.second);
    size_t idx = 0;
    int part = 1;
    double bytes = 0;
    std::vector<u8> data;
    auto last = std::chrono::steady_clock::now();
    std::error_code ec;
    fs::create_directories(outp.parent_path(), ec);
    while (idx < items.size())
    {
        fs::path op = outp;
        if (part > 1) { auto st = outp.stem().u16string(); op = outp.parent_path() / fs::path(st + u"_" + fs::path(std::to_string(part)).u16string() + outp.extension().u16string()); }
        fs::path tmp = op; tmp += ".tmp";
#ifdef _WIN32
        FILE* o = _wfopen(tmp.wstring().c_str(), L"wb");
#else
        FILE* o = fopen(tmp.c_str(), "wb");
#endif
        if (!o) { say("Не могу создать " + utf8(op) + "\n"); return 1; }
        u32 hdr0[2] = {0, 0};
        fwrite(hdr0, 4, 2, o);
        u64 pos = 8;
        std::vector<u8> table;
        while (idx < items.size())
        {
            const PackItem& it = items[idx];
            if (pos > 8 && pos + it.e->real > LIMIT) break;
            if (!load_entry(S, *it.e, data)) { say("  ! не читается: " + it.dst + "\n"); idx++; continue; }
            fwrite(data.data(), 1, data.size(), o);
            u16 bs = (u16)(16 + it.dst.size());
            table.insert(table.end(), (u8*)&bs, (u8*)&bs + 2);
            u32 v[3] = {(u32)data.size(), (u32)data.size(), 0};
            table.insert(table.end(), (u8*)v, (u8*)v + 12);
            table.insert(table.end(), it.dst.begin(), it.dst.end());
            u32 ptr = (u32)pos;
            table.insert(table.end(), (u8*)&ptr, (u8*)&ptr + 4);
            pos += data.size();
            bytes += data.size();
            idx++;
            auto now = std::chrono::steady_clock::now();
            if (now - last > std::chrono::milliseconds(500))
            {
                last = now;
                char b[160];
                snprintf(b, sizeof b, "\r  %5.1f%%  %s из %s   ", total > 0 ? bytes * 100.0 / total : 100.0, mb(bytes).c_str(), mb(total).c_str());
                say(b);
            }
        }
        u32 h1[2] = {1, (u32)table.size()};
        fwrite(h1, 4, 2, o);
        fwrite(table.data(), 1, table.size(), o);
        FSEEK(o, 4, SEEK_SET);
        u32 dsz = (u32)(pos - 8);
        fwrite(&dsz, 4, 1, o);
        fclose(o);
        fs::remove(op, ec);
        fs::rename(tmp, op, ec);
        if (ec) { say("Не могу переименовать " + utf8(tmp) + "\n"); return 1; }
        say("\r  готово: " + utf8(op.filename()) + " (" + mb((double)pos) + ")                    \n");
        part++;
    }
    return 0;
}

// ------------------------------------------------------------------ main
#ifdef _WIN32
int wmain(int argc, wchar_t** wargv)
{
    SetConsoleOutputCP(CP_UTF8);
    std::vector<fs::path> args;
    for (int i = 1; i < argc; i++) args.push_back(wargv[i]);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path exe_dir = fs::path(exe).parent_path();
#else
int main(int argc, char** argv)
{
    std::vector<fs::path> args;
    for (int i = 1; i < argc; i++) args.push_back(argv[i]);
    fs::path exe_dir = fs::absolute(argv[0]).parent_path();
#endif
    const bool interactive = args.empty();
    fs::path src, out;
    bool list = false, overwrite = false;
    fs::path pack_out, manifest;
    std::vector<std::string> masks;
    for (size_t i = 0; i < args.size(); i++)
    {
        std::string a = utf8(args[i]);
        if (a == "--src" && i + 1 < args.size()) src = args[++i];
        else if (a == "--out" && i + 1 < args.size()) out = args[++i];
        else if (a == "--list") list = true;
        else if (a == "--pack" && i + 2 < args.size()) { manifest = args[++i]; pack_out = args[++i]; }
        else if (a == "--overwrite") overwrite = true;
        else if (a == "-h" || a == "--help" || a == "/?")
        {
            say("Kitsune X-Ray Unpacker\n"
                "  kxr_unpack.exe [--src ПАПКА_ИГРЫ] [--out ПАПКА] [--list] [--overwrite] [маска ...]\n"
                "  маски: textures\\ui\\*  config\\*  *.ogg   (без масок — всё)\n"
                "  без --out: <папка игры>\\_unpacked\\gamedata\n"
                "  уже распакованные файлы того же размера пропускаются (--overwrite — заменить)\n"
                "  --pack СПИСОК.txt АРХИВ.xdb — собрать архив для mods_kxr по списку (+маска, -маска, =откуда куда, @deps)\n");
            return 0;
        }
        else
        {
            // маска: в cp1251 нижним регистром (кириллица в масках встречается редко)
#ifdef _WIN32
            int n = WideCharToMultiByte(1251, 0, args[i].c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string m(n > 0 ? n - 1 : 0, 0);
            if (n > 1) WideCharToMultiByte(1251, 0, args[i].c_str(), -1, m.data(), n, nullptr, nullptr);
#else
            std::string m = a;
#endif
            m = lower(m);
            if (m.size() > 9 && m.compare(0, 9, "gamedata\\") == 0) m = m.substr(9);
            masks.push_back(m);
        }
    }

    auto has_archives = [](const fs::path& d) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) return false;
        for (auto& e : fs::directory_iterator(d, ec))
        {
            std::string n = lower(utf8(e.path().filename()));
            if (n.find(".db") != std::string::npos || n.find(".xdb") != std::string::npos) return true;
        }
        return false;
    };
    if (src.empty()) src = has_archives(exe_dir) ? exe_dir : fs::current_path();
    src = fs::absolute(src);
    if (out.empty()) out = src / "_unpacked" / "gamedata";

    // архивы: корень по алфавиту, затем mods
    std::vector<Archive> arcs;
    for (fs::path dir : {src, src / "mods"})
    {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) continue;
        std::vector<fs::path> v;
        for (auto& e : fs::directory_iterator(dir, ec))
        {
            if (!e.is_regular_file()) continue;
            std::string n = lower(utf8(e.path().filename()));
            auto dot = n.rfind('.');
            if (dot == std::string::npos) continue;
            std::string ext = n.substr(dot);
            if (ext.compare(0, 3, ".db") == 0 || ext.compare(0, 4, ".xdb") == 0) v.push_back(e.path());
        }
        std::sort(v.begin(), v.end(), [](const fs::path& a, const fs::path& b) { return lower(utf8(a.filename())) < lower(utf8(b.filename())); });
        for (auto& p : v) { Archive A; A.path = p; arcs.push_back(A); }
    }
    say("Kitsune X-Ray Unpacker\nИгра:  " + utf8(src) + "\n");
    if (arcs.empty())
    {
        say("Архивы .db / .xdb не найдены. Положите kxr_unpack.exe в папку игры или укажите --src.\n");
        if (interactive) { say("\nНажмите Enter..."); getchar(); }
        return 1;
    }

    // таблицы; победитель — последний архив, где есть файл
    std::map<std::string, Entry> files;
    for (int i = 0; i < (int)arcs.size(); i++)
    {
        std::string err;
        if (!read_table(arcs[i], err)) { say("  ! " + utf8(arcs[i].path.filename()) + ": " + err + "\n"); continue; }
        say("  " + utf8(arcs[i].path.filename()) + ": файлов " + std::to_string(arcs[i].files.size()) + ", " + mb((double)arcs[i].size) + "\n");
        for (auto e : arcs[i].files)
        {
            std::string key = lower(e.name);
            if (!key.empty() && key.back() == '\\') continue; // папка
            if (!masks.empty())
            {
                bool hit = false;
                for (auto& m : masks) if (wild(m.c_str(), key.c_str())) { hit = true; break; }
                if (!hit) continue;
            }
            e.arc = i;
            files[key] = e;
        }
    }
    double total = 0;
    for (auto& kv : files) total += kv.second.real;
    say("Выбрано файлов: " + std::to_string(files.size()) + " (" + mb(total) + ")\n");

    if (!pack_out.empty())
    {
        std::vector<FILE*> fhp(arcs.size(), nullptr);
        Src S{&files, &arcs, &fhp};
        int r = do_pack(S, manifest, pack_out);
        for (auto f : fhp) if (f) fclose(f);
        if (interactive) { say("\nНажмите Enter..."); getchar(); }
        return r;
    }

    if (list)
    {
        for (auto& kv : files)
        {
            auto w = cp1251(kv.second.name);
            say(std::to_string(kv.second.real) + "\t" + utf8(fs::path(w)) + "\t[" + utf8(arcs[kv.second.arc].path.filename()) + "]\n");
        }
        if (interactive) { say("\nНажмите Enter..."); getchar(); }
        return 0;
    }

    say("Куда:  " + utf8(out) + "\n\n");
    std::vector<FILE*> fh(arcs.size(), nullptr);
    std::vector<u8> buf, dst;
    size_t done = 0, skipped = 0, failed = 0;
    double bytes = 0;
    auto t0 = std::chrono::steady_clock::now();
    auto last = t0;
    for (auto& kv : files)
    {
        const Entry& e = kv.second;
        std::u16string rel = cp1251(e.name);
        for (auto& c : rel) if (c == u'\\') c = u'/';
        fs::path dstp = out / fs::path(rel);
        std::error_code ec;
        if (!overwrite && fs::exists(dstp, ec) && fs::file_size(dstp, ec) == e.real) { skipped++; bytes += e.real; continue; }
        fs::create_directories(dstp.parent_path(), ec);
        FILE*& f = fh[e.arc];
        if (!f) f = open_r(arcs[e.arc].path);
        bool ok = f != nullptr;
        if (ok)
        {
            buf.resize(e.comp);
            FSEEK(f, (long long)e.ptr, SEEK_SET);
            ok = e.comp == 0 || fread(buf.data(), 1, e.comp, f) == e.comp;
        }
        const u8* data = buf.data();
        if (ok && e.real != e.comp)
        {
            dst.resize(e.real + 64);
            lzo_uint dl = e.real;
            ok = lzo1x_decompress_safe(buf.data(), e.comp, dst.data(), &dl, nullptr) == LZO_E_OK && dl == e.real;
            data = dst.data();
        }
        if (ok)
        {
#ifdef _WIN32
            FILE* o = _wfopen(dstp.wstring().c_str(), L"wb");
#else
            FILE* o = fopen(dstp.c_str(), "wb");
#endif
            ok = o && (e.real == 0 || fwrite(data, 1, e.real, o) == e.real);
            if (o) fclose(o);
        }
        if (ok) done++;
        else { failed++; say("  ! не удалось: " + utf8(fs::path(rel)) + "\n"); }
        bytes += e.real;
        auto now = std::chrono::steady_clock::now();
        if (now - last > std::chrono::milliseconds(500))
        {
            last = now;
            char b[160];
            snprintf(b, sizeof b, "\r  %5.1f%%  %s из %s   ", total > 0 ? bytes * 100.0 / total : 100.0, mb(bytes).c_str(), mb(total).c_str());
            say(b);
        }
    }
    for (auto f : fh) if (f) fclose(f);
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    char b[256];
    snprintf(b, sizeof b, "\r  100.0%%  %s                    \n\nГотово за %.0f с: распаковано %zu, уже было %zu, ошибок %zu.\n", mb(total).c_str(), sec, done, skipped, failed);
    say(b);
    if (interactive) { say("\nНажмите Enter..."); getchar(); }
    return failed ? 2 : 0;
}
