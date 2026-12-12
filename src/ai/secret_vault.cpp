#include "ai/secret_vault.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <wincred.h>
#include <dpapi.h>
#include <shlobj.h>
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "shell32.lib")
#endif

namespace lab::ai {

void SecretValue::wipe() noexcept {
    if (!m_val.empty()) {
#ifdef _WIN32
        SecureZeroMemory(m_val.data(), m_val.size());
#else
        volatile char* p = m_val.data();
        for (size_t i = 0; i < m_val.size(); ++i) p[i] = 0;
#endif
        m_val.clear();
    }
}

std::string maskSecretPreview(std::string_view value) {
    if (value.empty()) return "(vacía)";
    if (value.size() <= 8) return "***(" + std::to_string(value.size()) + ")";
    std::string head(value.substr(0, 3));
    std::string tail(value.substr(value.size() - 4));
    return head + "..." + tail;
}

bool MemorySecretVault::put(const std::string& ref, std::string_view value, std::string* err) {
    if (ref.empty()) {
        if (err) *err = "Referencia de secreto vacía";
        return false;
    }
    std::lock_guard<std::mutex> lk(m_mutex);
    m_map[ref] = std::string(value);
    return true;
}

bool MemorySecretVault::get(const std::string& ref, SecretValue& out, std::string* err) {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto it = m_map.find(ref);
    if (it == m_map.end()) {
        if (err) *err = "Secreto no encontrado: " + ref;
        return false;
    }
    out = SecretValue(it->second);
    return true;
}

bool MemorySecretVault::remove(const std::string& ref, std::string*) {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_map.erase(ref);
    return true;
}

std::vector<std::string> MemorySecretVault::list(std::string*) {
    std::lock_guard<std::mutex> lk(m_mutex);
    std::vector<std::string> out;
    out.reserve(m_map.size());
    for (const auto& kv : m_map) out.push_back(kv.first);
    return out;
}

namespace {

std::string fnv1aHex(std::string_view s) {
    uint64_t h1 = 14695981039346656037ULL;
    uint64_t h2 = 1099511628211ULL;
    for (unsigned char c : s) {
        h1 ^= c; h1 *= 1099511628211ULL;
        h2 ^= static_cast<uint64_t>(c) + 0x9e3779b97f4a7c15ULL; h2 *= 1099511628211ULL;
    }
    std::ostringstream os;
    os << std::hex << std::setfill('0') << std::setw(16) << h1 << std::setw(16) << h2;
    return os.str();
}

bool isValidRef(const std::string& ref) {
    if (ref.empty() || ref.size() > 256) return false;
    for (unsigned char c : ref) {
        if (c < 0x21 || c > 0x7e || c == '\\' || c == '*' || c == '?') return false;
    }
    return true;
}

#ifdef _WIN32
std::wstring widenUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrowUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

class WindowsSecretVault final : public ISecretVault {
public:
    explicit WindowsSecretVault(const std::string& appSubdir)
        : m_prefix(widenUtf8(appSubdir + "/")),
          m_enumFilter(widenUtf8(appSubdir + "/*")) {
        PWSTR local = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
            m_dpapiDir = std::filesystem::path(local) / widenUtf8(appSubdir) / L"protected-keys";
            CoTaskMemFree(local);
        }
    }

    bool put(const std::string& ref, std::string_view value, std::string* err) override {
        if (!isValidRef(ref)) {
            if (err) *err = "Referencia de secreto inválida";
            return false;
        }
        std::lock_guard<std::mutex> lk(m_mutex);
        // Si ya existe archivo DPAPI o excede límite CredMan, usar DPAPI protegido por usuario.
        if (hasDpapiFile(ref) || value.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
            return writeDpapiFile(ref, value, err);
        }
        std::string blob(value);
        std::wstring target = m_prefix + widenUtf8(ref);
        std::wstring user = L"tec-lab-emulator";
        CREDENTIALW cred{};
        cred.Type = CRED_TYPE_GENERIC;
        cred.TargetName = target.data();
        cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
        cred.CredentialBlob = reinterpret_cast<LPBYTE>(blob.data());
        cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
        cred.UserName = user.data();
        BOOL okw = CredWriteW(&cred, 0);
        DWORD wrErr = okw ? ERROR_SUCCESS : GetLastError();
        if (!blob.empty()) SecureZeroMemory(blob.data(), blob.size());

        if (!okw) {
            if (wrErr == ERROR_NOT_ENOUGH_MEMORY || wrErr == ERROR_OUTOFMEMORY ||
                wrErr == ERROR_NO_SYSTEM_RESOURCES || wrErr == ERROR_NOT_ENOUGH_QUOTA) {
                return writeDpapiFile(ref, value, err);
            }
            if (err) *err = "CredWriteW fallo (code=" + std::to_string(wrErr) + ")";
            return false;
        }

        // Comprobar lectura real (como en Servulus secret_store_win.cpp)
        PCREDENTIALW verified = nullptr;
        if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &verified)) {
            DWORD rdErr = GetLastError();
            if (rdErr == ERROR_NOT_FOUND) return writeDpapiFile(ref, value, err);
            if (err) *err = "CredReadW verificacion fallo (code=" + std::to_string(rdErr) + ")";
            return false;
        }
        bool match = verified->CredentialBlobSize == value.size() &&
                     (value.empty() || std::equal(value.begin(), value.end(),
                      reinterpret_cast<const char*>(verified->CredentialBlob)));
        if (verified->CredentialBlobSize) {
            SecureZeroMemory(verified->CredentialBlob, verified->CredentialBlobSize);
        }
        CredFree(verified);
        if (!match) {
            if (err) *err = "Verificacion de lectura de credencial no coincide";
            return false;
        }
        return true;
    }

    bool get(const std::string& ref, SecretValue& out, std::string* err) override {
        if (!isValidRef(ref)) {
            if (err) *err = "Referencia de secreto inválida";
            return false;
        }
        std::lock_guard<std::mutex> lk(m_mutex);
        if (hasDpapiFile(ref)) return readDpapiFile(ref, out, err);
        PCREDENTIALW cred = nullptr;
        std::wstring target = m_prefix + widenUtf8(ref);
        if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
            DWORD rdErr = GetLastError();
            if (err) *err = (rdErr == ERROR_NOT_FOUND)
                ? ("Secreto no encontrado: " + ref)
                : ("CredReadW fallo (code=" + std::to_string(rdErr) + ")");
            return false;
        }
        std::string blob(reinterpret_cast<const char*>(cred->CredentialBlob), cred->CredentialBlobSize);
        if (cred->CredentialBlobSize) {
            SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
        }
        CredFree(cred);
        out = SecretValue(std::move(blob));
        return true;
    }

    bool remove(const std::string& ref, std::string* err) override {
        if (!isValidRef(ref)) {
            if (err) *err = "Referencia de secreto inválida";
            return false;
        }
        std::lock_guard<std::mutex> lk(m_mutex);
        std::wstring target = m_prefix + widenUtf8(ref);
        if (!CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) && GetLastError() != ERROR_NOT_FOUND) {
            if (err) *err = "CredDeleteW fallo (code=" + std::to_string(GetLastError()) + ")";
            return false;
        }
        std::error_code ec;
        if (!m_dpapiDir.empty()) std::filesystem::remove(dpapiPath(ref), ec);
        return true;
    }

    std::vector<std::string> list(std::string* err) override {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<std::string> out;
        DWORD count = 0;
        PCREDENTIALW* creds = nullptr;
        if (CredEnumerateW(m_enumFilter.c_str(), 0, &count, &creds)) {
            for (DWORD i = 0; i < count; ++i) {
                std::wstring t(creds[i]->TargetName);
                if (t.rfind(m_prefix, 0) == 0) {
                    out.push_back(narrowUtf8(t.substr(m_prefix.size())));
                }
            }
            CredFree(creds);
        } else if (GetLastError() != ERROR_NOT_FOUND && err) {
            *err = "CredEnumerateW fallo (code=" + std::to_string(GetLastError()) + ")";
        }
        std::error_code ec;
        if (!m_dpapiDir.empty() && std::filesystem::exists(m_dpapiDir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(m_dpapiDir, ec)) {
                if (entry.path().extension() != L".dpapi") continue;
                std::string hdrRef;
                if (readDpapiHeader(entry.path(), hdrRef)) {
                    if (std::find(out.begin(), out.end(), hdrRef) == out.end()) out.push_back(hdrRef);
                }
            }
        }
        return out;
    }

    std::string backendName() const override { return "windows-credential-manager+dpapi"; }

private:
    static constexpr const char* kMagic = "TLSEC01\n";

    std::filesystem::path dpapiPath(const std::string& ref) const {
        return m_dpapiDir / widenUtf8(fnv1aHex(ref) + ".dpapi");
    }

    bool hasDpapiFile(const std::string& ref) const {
        if (m_dpapiDir.empty()) return false;
        std::error_code ec;
        return std::filesystem::exists(dpapiPath(ref), ec);
    }

    bool writeDpapiFile(const std::string& ref, std::string_view value, std::string* err) {
        if (m_dpapiDir.empty()) {
            if (err) *err = "Directorio DPAPI no disponible";
            return false;
        }
        std::error_code ec;
        std::filesystem::create_directories(m_dpapiDir, ec);
        DATA_BLOB inBlob{};
        inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(value.data()));
        inBlob.cbData = static_cast<DWORD>(value.size());
        DATA_BLOB outBlob{};
        if (!CryptProtectData(&inBlob, L"TECLabEmulatorAPIKey", nullptr, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
            if (err) *err = "CryptProtectData fallo (code=" + std::to_string(GetLastError()) + ")";
            return false;
        }
        auto dst = dpapiPath(ref);
        auto tmp = dst;
        tmp += L".tmp";
        std::ofstream os(tmp, std::ios::binary | std::ios::trunc);
        if (!os) {
            LocalFree(outBlob.pbData);
            if (err) *err = "No se pudo abrir archivo DPAPI temporal";
            return false;
        }
        os.write(kMagic, 8);
        uint32_t rlen = static_cast<uint32_t>(ref.size());
        os.write(reinterpret_cast<const char*>(&rlen), 4);
        os.write(ref.data(), static_cast<std::streamsize>(ref.size()));
        os.write(reinterpret_cast<const char*>(outBlob.pbData), static_cast<std::streamsize>(outBlob.cbData));
        os.close();
        LocalFree(outBlob.pbData);
        std::filesystem::rename(tmp, dst, ec);
        if (ec) {
            std::filesystem::remove(dst, ec);
            ec.clear();
            std::filesystem::rename(tmp, dst, ec);
        }
        if (ec) {
            if (err) *err = "Error renombrando archivo DPAPI";
            return false;
        }
        return true;
    }

    static bool readDpapiHeader(const std::filesystem::path& p, std::string& outRef) {
        std::ifstream is(p, std::ios::binary);
        if (!is) return false;
        char magic[8]{};
        is.read(magic, 8);
        if (!is || std::string_view(magic, 8) != kMagic) return false;
        uint32_t rlen = 0;
        is.read(reinterpret_cast<char*>(&rlen), 4);
        if (!is || rlen == 0 || rlen > 512) return false;
        outRef.resize(rlen);
        is.read(outRef.data(), rlen);
        return static_cast<bool>(is);
    }

    bool readDpapiFile(const std::string& ref, SecretValue& out, std::string* err) {
        std::ifstream is(dpapiPath(ref), std::ios::binary);
        if (!is) {
            if (err) *err = "No se pudo abrir archivo DPAPI";
            return false;
        }
        char magic[8]{};
        is.read(magic, 8);
        uint32_t rlen = 0;
        is.read(reinterpret_cast<char*>(&rlen), 4);
        if (!is || std::string_view(magic, 8) != kMagic || rlen == 0 || rlen > 512) {
            if (err) *err = "Cabecera DPAPI invalida";
            return false;
        }
        std::string hdr(rlen, '\0');
        is.read(hdr.data(), rlen);
        if (!is || hdr != ref) {
            if (err) *err = "Referencia DPAPI no coincide";
            return false;
        }
        std::vector<BYTE> cipher((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
        DATA_BLOB inBlob{};
        inBlob.pbData = cipher.data();
        inBlob.cbData = static_cast<DWORD>(cipher.size());
        DATA_BLOB outBlob{};
        if (!CryptUnprotectData(&inBlob, nullptr, nullptr, nullptr, nullptr,
                                CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
            if (err) *err = "CryptUnprotectData fallo (code=" + std::to_string(GetLastError()) + ")";
            return false;
        }
        std::string plain(reinterpret_cast<const char*>(outBlob.pbData), outBlob.cbData);
        if (outBlob.cbData) SecureZeroMemory(outBlob.pbData, outBlob.cbData);
        LocalFree(outBlob.pbData);
        out = SecretValue(std::move(plain));
        return true;
    }

    std::wstring m_prefix;
    std::wstring m_enumFilter;
    std::filesystem::path m_dpapiDir;
    std::mutex m_mutex;
};
#endif

} // namespace

std::unique_ptr<ISecretVault> makePlatformSecretVault(const std::string& appSubdir) {
#ifdef _WIN32
    return std::make_unique<WindowsSecretVault>(appSubdir);
#else
    (void)appSubdir;
    return std::make_unique<MemorySecretVault>();
#endif
}

std::string defaultUserConfigDir() {
#ifdef _WIN32
    PWSTR local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
        std::filesystem::path p = std::filesystem::path(local) / L"TEC_Lab_Emulator";
        CoTaskMemFree(local);
        std::error_code ec;
        std::filesystem::create_directories(p, ec);
        return narrowUtf8(p.wstring());
    }
#endif
    return ".";
}

} // namespace lab::ai
