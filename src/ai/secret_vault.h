#pragma once
// Almacenamiento cifrado de API keys (adaptado de Servulus secret_store_win.cpp).
// Las configuraciones y logs solo conservan etiquetas/referencias; nunca secretos en texto plano.

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace lab::ai {

// Valor secreto RAII que limpia su memoria al destruirse y nunca se imprime.
class SecretValue {
public:
    SecretValue() = default;
    explicit SecretValue(std::string v) : m_val(std::move(v)) {}
    SecretValue(const SecretValue&) = delete;
    SecretValue& operator=(const SecretValue&) = delete;
    SecretValue(SecretValue&& o) noexcept : m_val(std::move(o.m_val)) { o.wipe(); }
    SecretValue& operator=(SecretValue&& o) noexcept {
        if (this != &o) {
            wipe();
            m_val = std::move(o.m_val);
            o.wipe();
        }
        return *this;
    }
    ~SecretValue() { wipe(); }

    std::string_view reveal() const noexcept { return m_val; }
    bool empty() const noexcept { return m_val.empty(); }

private:
    void wipe() noexcept;
    std::string m_val;
};

class ISecretVault {
public:
    virtual ~ISecretVault() = default;
    virtual bool put(const std::string& ref, std::string_view value, std::string* err = nullptr) = 0;
    virtual bool get(const std::string& ref, SecretValue& out, std::string* err = nullptr) = 0;
    virtual bool remove(const std::string& ref, std::string* err = nullptr) = 0;
    virtual std::vector<std::string> list(std::string* err = nullptr) = 0;
    virtual std::string backendName() const = 0;
};

// Almacén en memoria aislado para pruebas unitarias (sin tocar credenciales del usuario).
class MemorySecretVault final : public ISecretVault {
public:
    bool put(const std::string& ref, std::string_view value, std::string* err = nullptr) override;
    bool get(const std::string& ref, SecretValue& out, std::string* err = nullptr) override;
    bool remove(const std::string& ref, std::string* err = nullptr) override;
    std::vector<std::string> list(std::string* err = nullptr) override;
    std::string backendName() const override { return "memory"; }

private:
    std::mutex m_mutex;
    std::map<std::string, std::string> m_map;
};

// Devuelve vista enmascarada segura (ej. "sk-...4f9a"), nunca el secreto completo.
std::string maskSecretPreview(std::string_view value);

// Almacén nativo de plataforma: Windows Credential Manager + DPAPI per-user fallback.
std::unique_ptr<ISecretVault> makePlatformSecretVault(const std::string& appSubdir = "TEC_Lab_Emulator");

// Directorio persistente de configuración de usuario (%LOCALAPPDATA%\TEC_Lab_Emulator).
std::string defaultUserConfigDir();

} // namespace lab::ai
