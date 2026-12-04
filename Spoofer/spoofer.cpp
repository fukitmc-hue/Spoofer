// =====================================================================
//  Venice HWID Spoofer  --  single file, C++17, Win32, zero dependencies
//  Build:  see build.bat   |   Run as Administrator. Reboot afterwards.
// =====================================================================
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <winioctl.h>
#include <shellapi.h>
#include <conio.h>
#include <string>
#include <vector>
#include <random>
#include <cstdio>
#include <cstdint>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

static std::mt19937_64 g_rng;
static HANDLE g_out;
static std::wstring g_backupDir;
static std::wstring g_backupFile;

// ------------------------------------------------------------------ io
static void Color(WORD c) { SetConsoleTextAttribute(g_out, c); }
static void Say(const wchar_t* s) { Color(7); wprintf(L"%s\n", s); }
static void Ok(const wchar_t* s)  { Color(10); wprintf(L"  [ OK ] %s\n", s); Color(7); }
static void Bad(const wchar_t* s) { Color(12); wprintf(L"  [FAIL] %s\n", s); Color(7); }
static void Note(const wchar_t* s){ Color(8);  wprintf(L"  .      %s\n", s); Color(7); }

static void InitRng()
{
    std::random_device rd;
    uint64_t seed = ((uint64_t)rd() << 32) ^ (uint64_t)rd();
    seed ^= GetTickCount64() * 0x9E3779B97F4A7C15ull;
    seed ^= ((uint64_t)GetCurrentProcessId() << 20);
    g_rng.seed(seed);
}

static std::wstring RandHex(size_t n)
{
    static const wchar_t* d = L"0123456789ABCDEF";
    std::wstring s(n, L'0');
    for (auto& c : s) c = d[g_rng() % 16];
    return s;
}

static std::wstring RandAlnum(size_t n)
{
    static const wchar_t* d = L"ABCDEFGHJKLMNPQRSTUVWXYZ0123456789";
    std::wstring s(n, L'A');
    for (auto& c : s) c = d[g_rng() % 34];
    return s;
}

static std::wstring NewGuid()
{
    std::wstring h = RandHex(32);
    return h.substr(0,8) + L"-" + h.substr(8,4) + L"-" + h.substr(12,4)
         + L"-" + h.substr(16,4) + L"-" + h.substr(20,12);
}

static std::vector<uint8_t> HexToBytes(const std::wstring& h)
{
    std::vector<uint8_t> v;
    for (size_t i = 0; i + 1 < h.size(); i += 2)
    {
        auto nib = [](wchar_t c) -> int {
            if (c >= L'0' && c <= L'9') return c - L'0';
            if (c >= L'A' && c <= L'F') return c - L'A' + 10;
            if (c >= L'a' && c <= L'f') return c - L'a' + 10;
            return 0;
        };
        v.push_back((uint8_t)((nib(h[i]) << 4) | nib(h[i+1])));
    }
    return v;
}

static std::wstring BytesToHex(const std::vector<uint8_t>& v)
{
    static const wchar_t* d = L"0123456789ABCDEF";
    std::wstring s;
    s.reserve(v.size() * 2);
    for (uint8_t b : v) { s += d[b >> 4]; s += d[b & 0xF]; }
    return s;
}

static std::string ToUtf8(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), 0, 0, 0, 0);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, 0, 0);
    return s;
}

static std::wstring FromUtf8(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), 0, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

// -------------------------------------------------------------- backup
static void BackupSave(const std::wstring& key, const std::vector<uint8_t>& data)
{
    if (g_backupFile.empty()) return;
    FILE* f = _wfopen(g_backupFile.c_str(), L"ab");
    if (!f) return;
    std::string k = ToUtf8(key), v = ToUtf8(BytesToHex(data));
    fprintf(f, "%s\t%s\n", k.c_str(), v.c_str());
    fclose(f);
}

static void BackupSaveStr(const std::wstring& key, const std::wstring& val)
{
    std::vector<uint8_t> b(val.begin(), val.end());
    b.push_back(0); b.pop_back();
    std::vector<uint8_t> raw;
    for (wchar_t c : val) raw.push_back((uint8_t)(c & 0xFF));
    BackupSave(key, raw);
}

static void SetupBackupDir()
{
    wchar_t pd[MAX_PATH] = {0};
    if (!GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH)) return;
    g_backupDir = std::wstring(pd) + L"\\VeniceHWID";
    CreateDirectoryW(g_backupDir.c_str(), 0);
    g_backupFile = g_backupDir + L"\\backup.dat";
}

// ------------------------------------------------------------ registry
static bool RegSetStr(HKEY root, const wchar_t* sub, const wchar_t* name, const std::wstring& val)
{
    HKEY k;
    if (RegCreateKeyExW(root, sub, 0, 0, 0, KEY_SET_VALUE, 0, &k, 0) != ERROR_SUCCESS) return false;
    LSTATUS st = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val.c_str(),
                                (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return st == ERROR_SUCCESS;
}

static bool RegSetDword(HKEY root, const wchar_t* sub, const wchar_t* name, DWORD v)
{
    HKEY k;
    if (RegCreateKeyExW(root, sub, 0, 0, 0, KEY_SET_VALUE, 0, &k, 0) != ERROR_SUCCESS) return false;
    LSTATUS st = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(k);
    return st == ERROR_SUCCESS;
}

static bool RegGetStr(HKEY root, const wchar_t* sub, const wchar_t* name, std::wstring& out)
{
    HKEY k;
    if (RegOpenKeyExW(root, sub, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, sz = 0;
    bool ok = false;
    if (RegQueryValueExW(k, name, 0, &type, 0, &sz) == ERROR_SUCCESS
        && (type == REG_SZ || type == REG_EXPAND_SZ) && sz >= 2)
    {
        std::vector<wchar_t> buf(sz / sizeof(wchar_t) + 1, 0);
        if (RegQueryValueExW(k, name, 0, &type, (BYTE*)buf.data(), &sz) == ERROR_SUCCESS)
        { out = buf.data(); ok = true; }
    }
    RegCloseKey(k);
    return ok;
}

static bool RegGetBin(HKEY root, const wchar_t* sub, const wchar_t* name, std::vector<uint8_t>& out)
{
    HKEY k;
    if (RegOpenKeyExW(root, sub, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, sz = 0;
    bool ok = false;
    if (RegQueryValueExW(k, name, 0, &type, 0, &sz) == ERROR_SUCCESS && type == REG_BINARY && sz > 0)
    {
        out.resize(sz);
        if (RegQueryValueExW(k, name, 0, &type, out.data(), &sz) == ERROR_SUCCESS)
        { out.resize(sz); ok = true; }
    }
    RegCloseKey(k);
    return ok;
}

static bool RegSetBin(HKEY root, const wchar_t* sub, const wchar_t* name, const std::vector<uint8_t>& d)
{
    HKEY k;
    if (RegCreateKeyExW(root, sub, 0, 0, 0, KEY_SET_VALUE, 0, &k, 0) != ERROR_SUCCESS) return false;
    LSTATUS st = RegSetValueExW(k, name, 0, REG_BINARY, d.data(), (DWORD)d.size());
    RegCloseKey(k);
    return st == ERROR_SUCCESS;
}

// ---------------------------------------------------------- windows ids
static void SpoofWindowsIds()
{
    const wchar_t* CRYPTO = L"SOFTWARE\\Microsoft\\Cryptography";
    const wchar_t* SQM    = L"SOFTWARE\\Microsoft\\SQMClient";
    const wchar_t* NT     = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    const wchar_t* WU     = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate";

    std::wstring cur;
    if (RegGetStr(HKEY_LOCAL_MACHINE, CRYPTO, L"MachineGuid", cur))
    { BackupSaveStr(L"machineguid", cur); RegSetStr(HKEY_LOCAL_MACHINE, CRYPTO, L"MachineGuid", NewGuid()) ? Ok(L"MachineGuid") : Bad(L"MachineGuid"); }
    else Bad(L"MachineGuid (read)");

    if (RegGetStr(HKEY_LOCAL_MACHINE, SQM, L"MachineId", cur))
    { BackupSaveStr(L"sqmid", cur); RegSetStr(HKEY_LOCAL_MACHINE, SQM, L"MachineId", L"{" + NewGuid() + L"}") ? Ok(L"SQM MachineId") : Bad(L"SQM MachineId"); }

    if (RegGetStr(HKEY_LOCAL_MACHINE, WU, L"SusClientId", cur))
    { BackupSaveStr(L"susclient", cur); RegSetStr(HKEY_LOCAL_MACHINE, WU, L"SusClientId", NewGuid()) ? Ok(L"SusClientId") : Bad(L"SusClientId"); }

    if (RegGetStr(HKEY_LOCAL_MACHINE, NT, L"ProductId", cur))
    {
        BackupSaveStr(L"productid", cur);
        std::wstring pid = L"00330-" + RandAlnum(5) + L"-" + RandAlnum(5) + L"-" + RandAlnum(5) + L"-" + RandAlnum(5);
        RegSetStr(HKEY_LOCAL_MACHINE, NT, L"ProductId", pid) ? Ok(L"ProductId") : Bad(L"ProductId");
    }

    DWORD now = (DWORD)time(nullptr);
    DWORD fake = now - (DWORD)(g_rng() % (60ull * 60 * 24 * 900));
    BackupSave(L"installdate", { (uint8_t)(fake), (uint8_t)(fake >> 8), (uint8_t)(fake >> 16), (uint8_t)(fake >> 24) });
    RegSetDword(HKEY_LOCAL_MACHINE, NT, L"InstallDate", fake) ? Ok(L"InstallDate") : Bad(L"InstallDate");
}

// ---------------------------------------------------------------- smbios
static void SpoofSMBIOS()
{
    const wchar_t* SUB = L"SYSTEM\\CurrentControlSet\\Services\\mssmbios\\Data";
    std::vector<uint8_t> blob;
    if (!RegGetBin(HKEY_LOCAL_MACHINE, SUB, L"SMBiosData", blob) || blob.size() < 64)
    { Bad(L"SMBiosData read"); return; }

    BackupSave(L"smbios", blob);

    size_t magic = SIZE_MAX;
    for (size_t i = 0; i + 4 <= blob.size(); i++)
        if (blob[i] == 'R' && blob[i+1] == 'S' && blob[i+2] == 'M' && blob[i+3] == 'B') { magic = i; break; }
    if (magic == SIZE_MAX) { Bad(L"RSMB header not found"); return; }

    size_t tableOff = magic + 12;
    if (tableOff + 8 > blob.size()) { Bad(L"table out of range"); return; }

    uint32_t len = 0;
    memcpy(&len, blob.data() + magic + 8, 4);
    size_t end = tableOff + len;
    if (end > blob.size()) end = blob.size();

    bool touched = false;
    size_t p = tableOff;

    while (p + 4 <= end)
    {
        uint8_t type = blob[p];
        uint8_t slen = blob[p+1];
        if (slen < 4 || p + slen > end) break;

        size_t q = p + slen;
        std::vector<std::pair<size_t,size_t>> strs;
        while (q < end)
        {
            if (blob[q] == 0) { q++; break; }
            size_t s = q;
            while (q < end && blob[q] != 0) q++;
            strs.push_back({ s, q - s });
            q++;
        }

        auto rndStr = [&](uint8_t idx) {
            if (idx == 0 || idx > strs.size()) return;
            auto [off, ln] = strs[idx - 1];
            if (!ln) return;
            static const wchar_t* d = L"ABCDEFGHJKLMNPQRSTUVWXYZ0123456789";
            for (size_t i = 0; i < ln; i++) blob[off + i] = (uint8_t)d[g_rng() % 34];
            touched = true;
        };

        if (type == 1)
        {
            if (slen >= 0x19)
            {
                for (int i = 0; i < 16; i++) blob[p + 8 + i] = (uint8_t)(g_rng() & 0xFF);
                blob[p + 8 + 6] = (uint8_t)((blob[p + 8 + 6] & 0x0F) | 0x40); // v4
                blob[p + 8 + 8] = (uint8_t)((blob[p + 8 + 8] & 0x3F) | 0x80); // RFC variant
                touched = true;
            }
            rndStr(blob[p + 7]);                        // system serial
            if (slen > 0x19) rndStr(blob[p + 0x19]);    // SKU
            if (slen > 0x1A) rndStr(blob[p + 0x1A]);    // family
        }
        else if (type == 2) rndStr(blob[p + 7]);        // baseboard serial
        else if (type == 3) rndStr(blob[p + 7]);        // chassis serial

        blob[p + 4] = 0;
        uint8_t sum = 0;
        for (size_t i = 0; i < slen; i++) sum += blob[p + i];
        blob[p + 4] = (uint8_t)((0x100 - sum) & 0xFF);

        if (type == 127) break;
        p = q;
    }

    if (!touched) { Bad(L"no structures patched"); return; }
    RegSetBin(HKEY_LOCAL_MACHINE, SUB, L"SMBiosData", blob)
        ? Ok(L"SMBIOS UUID + serials + checksums")
        : Bad(L"SMBIOS write");
}

// -------------------------------------------------------- volume serial
static bool GetBootSerial(wchar_t drive, std::vector<uint8_t>& out)
{
    wchar_t root[4] = { drive, L':', L'\\', 0 };
    wchar_t fs[64] = {0};
    DWORD spc, bps, fc, tc;
    if (!GetVolumeInformationW(root, 0,0,0,0,0, fs, 64)) return false;
    if (!GetDiskFreeSpaceW(root, &spc, &bps, &fc, &tc)) return false;
    if (!bps || bps > 4096) bps = 512;

    std::wstring dev = L"\\\\.\\"; dev += drive; dev += L":";
    HANDLE h = CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return false;

    BYTE* buf = (BYTE*)VirtualAlloc(0, bps, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) { CloseHandle(h); return false; }

    DWORD br = 0;
    SetFilePointer(h, 0, 0, FILE_BEGIN);
    bool ok = ReadFile(h, buf, bps, &br, 0) && br >= 0x2F;
    if (ok) out.assign(buf + 0x27, buf + 0x27 + 8);
    VirtualFree(buf, 0, MEM_RELEASE);
    CloseHandle(h);
    return ok;
}

static bool WriteBootSerial(wchar_t drive, const uint8_t* serial, size_t n)
{
    wchar_t root[4] = { drive, L':', L'\\', 0 };
    wchar_t fs[64] = {0};
    DWORD spc, bps, fc, tc;
    if (!GetVolumeInformationW(root, 0,0,0,0,0, fs, 64)) return false;
    if (!GetDiskFreeSpaceW(root, &spc, &bps, &fc, &tc)) return false;
    if (!bps || bps > 4096) bps = 512;

    std::wstring dev = L"\\\\.\\"; dev += drive; dev += L":";
    HANDLE h = CreateFileW(dev.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return false;

    DWORD br = 0;
    DeviceIoControl(h, FSCTL_LOCK_VOLUME, 0,0,0,0,&br,0);
    DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, 0,0,0,0,&br,0);

    BYTE* buf = (BYTE*)VirtualAlloc(0, bps, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) { CloseHandle(h); return false; }

    SetFilePointer(h, 0, 0, FILE_BEGIN);
    bool ok = ReadFile(h, buf, bps, &br, 0) && br >= 0x2F;
    if (ok)
    {
        memcpy(buf + 0x27, serial, n);
        DWORD bw = 0;
        SetFilePointer(h, 0, 0, FILE_BEGIN);
        ok = WriteFile(h, buf, bps, &bw, 0) && bw == bps;
        FlushFileBuffers(h);
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, 0,0,0,0,&br,0);
    CloseHandle(h);
    return ok;
}

static void SpoofVolume()
{
    wchar_t win[MAX_PATH] = {0};
    if (!GetWindowsDirectoryW(win, MAX_PATH)) { Bad(L"locate system drive"); return; }
    wchar_t drive = win[0];

    wchar_t root[4] = { drive, L':', L'\\', 0 };
    wchar_t fs[64] = {0};
    GetVolumeInformationW(root, 0,0,0,0,0, fs, 64);
    bool ntfs = (_wcsicmp(fs, L"NTFS") == 0);
    size_t n = ntfs ? 8 : 4;

    std::vector<uint8_t> orig;
    if (!GetBootSerial(drive, orig)) { Bad(L"read boot sector"); return; }
    BackupSave(L"volserial", orig);

    std::vector<uint8_t> neu(n);
    for (auto& b : neu) b = (uint8_t)(g_rng() & 0xFF);

    WriteBootSerial(drive, neu.data(), n) ? Ok(L"volume serial (boot sector)") : Bad(L"volume serial write");
}

// ------------------------------------------------------------------- mac
static bool IsVirtual(const std::wstring& desc)
{
    std::wstring d = desc;
    for (auto& c : d) c = towlower(c);
    const wchar_t* bad[] = { L"virtual", L"wan miniport", L"vmware", L"hyper-v",
                             L"tap-", L"loopback", L"vpn", L"bluetooth", L"teredo",
                             L"wi-fi direct", L"microsoft kernel debug" };
    for (auto* b : bad) if (wcsstr(d.c_str(), b)) return true;
    return false;
}

static void SpoofMac()
{
    const wchar_t* CLS = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, CLS, 0, KEY_ENUMERATE_SUB_KEYS, &k) != ERROR_SUCCESS)
    { Bad(L"open NIC class"); return; }

    int done = 0;
    for (DWORD i = 0; ; i++)
    {
        wchar_t sub[64]; DWORD cch = 64;
        if (RegEnumKeyExW(k, i, sub, &cch, 0,0,0,0) != ERROR_SUCCESS) break;

        std::wstring sk = std::wstring(CLS) + L"\\" + sub;
        std::wstring desc, inst;
        if (!RegGetStr(HKEY_LOCAL_MACHINE, sk.c_str(), L"DriverDesc", desc)) continue;
        if (!RegGetStr(HKEY_LOCAL_MACHINE, sk.c_str(), L"NetCfgInstanceId", inst)) continue;
        if (IsVirtual(desc)) continue;

        std::wstring orig;
        if (RegGetStr(HKEY_LOCAL_MACHINE, sk.c_str(), L"NetworkAddress", orig))
            BackupSaveStr(L"mac_" + std::wstring(sub), orig);

        wchar_t first[3];
        swprintf_s(first, L"%02X", (unsigned)((g_rng() & 0xFC) | 0x02));
        std::wstring mac = first + RandHex(10);

        if (RegSetStr(HKEY_LOCAL_MACHINE, sk.c_str(), L"NetworkAddress", mac)) done++;
    }
    RegCloseKey(k);

    if (done) Ok((L"MAC address on " + std::to_wstring(done) + L" adapter(s)").c_str());
    else Bad(L"no physical adapter patched");
}

// --------------------------------------------------------------- roblox
static void DeleteDirContents(const std::wstring& dir)
{
    std::wstring pat = dir + L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        std::wstring p = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        { DeleteDirContents(p); RemoveDirectoryW(p.c_str()); }
        else { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void CleanRoblox()
{
    wchar_t la[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH))
    {
        std::wstring base = std::wstring(la) + L"\\Roblox\\";
        DeleteDirContents(base + L"logs");
        DeleteDirContents(base + L"http");
        DeleteDirContents(base + L"LocalStorage");
        Ok(L"Roblox logs / http / LocalStorage");
    }

    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Roblox\\RobloxPlayer");
    Ok(L"Roblox tracker ID");

    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Roblox\\RobloxStudio\\LoggedInUsersStore");
    Ok(L"Roblox Studio session store");
}

// --------------------------------------------------------------- restore
static void Restore()
{
    FILE* f = _wfopen(g_backupFile.c_str(), L"rb");
    if (!f) { Bad(L"no backup found"); return; }

    char line[65536];
    int okc = 0;
    while (fgets(line, sizeof(line), f))
    {
        char* tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        std::string val = tab + 1;
        while (!val.empty() && (val.back() == '\n' || val.back() == '\r')) val.pop_back();

        std::wstring key = FromUtf8(line);
        std::vector<uint8_t> data = HexToBytes(FromUtf8(val));

        if (key == L"machineguid")
            okc += RegSetStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid", FromUtf8(val)) ? 1 : 0;
        else if (key == L"sqmid")
            okc += RegSetStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\SQMClient", L"MachineId", FromUtf8(val)) ? 1 : 0;
        else if (key == L"susclient")
            okc += RegSetStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate", L"SusClientId", FromUtf8(val)) ? 1 : 0;
        else if (key == L"productid")
            okc += RegSetStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductId", FromUtf8(val)) ? 1 : 0;
        else if (key == L"installdate" && data.size() == 4)
        {
            DWORD v; memcpy(&v, data.data(), 4);
            okc += RegSetDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"InstallDate", v) ? 1 : 0;
        }
        else if (key == L"smbios")
            okc += RegSetBin(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mssmbios\\Data", L"SMBiosData", data) ? 1 : 0;
        else if (key == L"volserial" && data.size() >= 4)
        {
            wchar_t win[MAX_PATH] = {0};
            if (GetWindowsDirectoryW(win, MAX_PATH))
                okc += WriteBootSerial(win[0], data.data(), data.size() >= 8 ? 8 : 4) ? 1 : 0;
        }
        else if (key.rfind(L"mac_", 0) == 0)
        {
            std::wstring sub = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\" + key.substr(4);
            if (FromUtf8(val).empty()) { HKEY hk; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub.c_str(), 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) { RegDeleteValueW(hk, L"NetworkAddress"); RegCloseKey(hk); okc++; } }
            else okc += RegSetStr(HKEY_LOCAL_MACHINE, sub.c_str(), L"NetworkAddress", FromUtf8(val)) ? 1 : 0;
        }
    }
    fclose(f);

    wprintf(L"\n  restored %d value(s)\n", okc);
}

// ------------------------------------------------------------------ main
static bool Elevated()
{
    HANDLE t;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    TOKEN_ELEVATION te = {0};
    DWORD sz = 0;
    bool e = GetTokenInformation(t, TokenElevation, &te, sizeof(te), &sz) && te.TokenIsElevated;
    CloseHandle(t);
    return e;
}

static bool Elevate()
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(0, exe, MAX_PATH);
    SHELLEXECUTEINFOW si = { sizeof(si) };
    si.lpVerb = L"runas";
    si.lpFile = exe;
    si.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&si) != 0;
}

static void Banner()
{
    system("cls");
    Color(11);
    wprintf(L"\n");
    wprintf(L"  ============================================\n");
    wprintf(L"        V E N I C E   H W I D   S P O O F E R\n");
    wprintf(L"           roblox + every other title\n");
    wprintf(L"  ============================================\n\n");
    Color(8);
    wprintf(L"  reboot after spoofing. restore point: %s\n\n", g_backupFile.c_str());
    Color(7);
}

static void FullSpoof()
{
    Say(L"\n  running full spoof...\n");
    SpoofWindowsIds();
    SpoofSMBIOS();
    SpoofVolume();
    SpoofMac();
    CleanRoblox();
}

int wmain()
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    SetConsoleTitleW(L"Venice HWID Spoofer");
    InitRng();
    SetupBackupDir();

    if (!Elevated())
    {
        wprintf(L"  need administrator, elevating...\n");
        if (Elevate()) return 0;
        wprintf(L"  elevation failed. right-click -> Run as administrator.\n");
        system("pause");
        return 1;
    }

    for (;;)
    {
        Banner();
        wprintf(L"   [1] full spoof  (recommended)\n");
        wprintf(L"   [2] windows ids\n");
        wprintf(L"   [3] smbios / motherboard\n");
        wprintf(L"   [4] system drive serial\n");
        wprintf(L"   [5] mac addresses\n");
        wprintf(L"   [6] clean roblox traces\n");
        wprintf(L"   [7] restore backup\n");
        wprintf(L"   [0] exit\n\n");
        wprintf(L"  > ");

        wchar_t c = _getwch();
        wprintf(L"%c\n", c);

        switch (c)
        {
        case L'1': FullSpoof(); break;
        case L'2': SpoofWindowsIds(); break;
        case L'3': SpoofSMBIOS(); break;
        case L'4': SpoofVolume(); break;
        case L'5': SpoofMac(); break;
        case L'6': CleanRoblox(); break;
        case L'7': Restore(); break;
        case L'0': return 0;
        default: continue;
        }

        Color(14);
        wprintf(L"\n  done. REBOOT now, then launch the game.\n");
        Color(7);
        system("pause");
    }
}