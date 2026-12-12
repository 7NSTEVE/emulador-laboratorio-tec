#include "ai/key_ring.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <regex>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

namespace lab::ai {

using namespace std::chrono_literals;

std::string keyStrategyToString(KeyStrategy s) {
    return s == KeyStrategy::RoundRobin ? "round_robin" : "failover";
}

std::optional<KeyStrategy> keyStrategyFromString(std::string_view s) {
    if (s == "failover") return KeyStrategy::Failover;
    if (s == "round_robin") return KeyStrategy::RoundRobin;
    return std::nullopt;
}

int64_t nowEpochMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

namespace {

std::string toLowerAscii(std::string_view s) {
    std::string out(s.size(), '\0');
    for (size_t i = 0; i < s.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    }
    return out;
}

std::optional<int64_t> parseSeconds(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    int64_t v = 0;
    auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc{} || v < 0) return std::nullopt;
    return v;
}

bool contains(const std::string& haystack, std::string_view needle) {
    return haystack.find(needle) != std::string::npos;
}

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

class WinHttpTransport final : public IHttpTransport {
public:
    HttpResponse send(const HttpRequest& req) override {
        HttpResponse resp;
        std::wstring wurl = utf8ToWide(req.url);
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[512]{};
        wchar_t pathBuf[2048]{};
        wchar_t extraBuf[2048]{};
        uc.lpszHostName = hostBuf;  uc.dwHostNameLength = 512;
        uc.lpszUrlPath = pathBuf;   uc.dwUrlPathLength = 2048;
        uc.lpszExtraInfo = extraBuf; uc.dwExtraInfoLength = 2048;
        if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
            resp.transportError = "URL invalida: " + req.url;
            return resp;
        }
        std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
        std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
        if (path.empty()) path = L"/";
        if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
            path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
        }

        const bool isLoopback = (host == L"127.0.0.1" || host == L"localhost" || host == L"::1" || host == L"[::1]");
        const DWORD accessType = isLoopback ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
        HINTERNET hSession = WinHttpOpen(L"TECLabEmulator/1.5", accessType,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) {
            resp.transportError = "WinHttpOpen fallo (" + std::to_string(GetLastError()) + ")";
            return resp;
        }
        WinHttpSetTimeouts(hSession, req.timeoutMs, req.timeoutMs, req.timeoutMs, req.timeoutMs);

        HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
        if (!hConnect) {
            resp.transportError = "WinHttpConnect fallo (" + std::to_string(GetLastError()) + ")";
            WinHttpCloseHandle(hSession);
            return resp;
        }

        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        std::wstring wmethod = utf8ToWide(req.method.empty() ? "POST" : req.method);
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, wmethod.c_str(), path.c_str(),
                                                nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hRequest) {
            resp.transportError = "WinHttpOpenRequest fallo (" + std::to_string(GetLastError()) + ")";
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return resp;
        }

        std::wstring hdrBlock;
        for (const auto& h : req.headers) {
            hdrBlock += utf8ToWide(h.name + ": " + h.value + "\r\n");
        }
        if (!hdrBlock.empty()) {
            WinHttpAddRequestHeaders(hRequest, hdrBlock.c_str(), static_cast<DWORD>(hdrBlock.size()),
                                     WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
            SecureZeroMemory(hdrBlock.data(), hdrBlock.size() * sizeof(wchar_t));
        }

        BOOL sent = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                       req.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(req.body.data()),
                                       static_cast<DWORD>(req.body.size()),
                                       static_cast<DWORD>(req.body.size()), 0);
        if (!sent || !WinHttpReceiveResponse(hRequest, nullptr)) {
            resp.transportError = "WinHTTP error (" + std::to_string(GetLastError()) + ")";
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return resp;
        }

        DWORD statusCode = 0, statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
        resp.status = static_cast<int>(statusCode);

        // Capturar Retry-After si viene del proveedor
        DWORD raSize = 0;
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX,
                            nullptr, &raSize, WINHTTP_NO_HEADER_INDEX);
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && raSize > 0 && raSize < 512) {
            std::wstring ra(raSize / sizeof(wchar_t), L'\0');
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX,
                                    ra.data(), &raSize, WINHTTP_NO_HEADER_INDEX)) {
                while (!ra.empty() && ra.back() == L'\0') ra.pop_back();
                resp.headers.push_back({"Retry-After", wideToUtf8(ra)});
            }
        }

        std::string body;
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hRequest, chunk.data(), avail, &read) || read == 0) break;
            body.append(chunk.data(), read);
            if (body.size() > 4U * 1024U * 1024U) break;
        }
        resp.body = std::move(body);
        resp.transportOk = true;

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }
};
#endif

} // namespace

std::unique_ptr<IHttpTransport> makeWinHttpTransport() {
#ifdef _WIN32
    return std::make_unique<WinHttpTransport>();
#else
    return nullptr;
#endif
}

std::optional<KeyFailure> classifyKeyFailure(int status,
                                             const std::vector<HttpHeader>& headers,
                                             std::string_view body) {
    const std::string lower = toLowerAscii(body.substr(0, std::min<size_t>(body.size(), 16384)));
    const bool exhausted = contains(lower, "insufficient_quota") ||
                           contains(lower, "credit balance") ||
                           contains(lower, "exceeded your current quota") ||
                           contains(lower, "billing");
    switch (status) {
        case 401: return KeyFailure{30min, "HTTP 401: llave rechazada"};
        case 402: return KeyFailure{1h, "HTTP 402: pago o saldo requerido"};
        case 403: return KeyFailure{0ms, "HTTP 403: acceso denegado para esta llave"};
        case 429: {
            std::chrono::milliseconds wait = exhausted ? std::chrono::milliseconds(1h) : std::chrono::milliseconds(60s);
            for (const auto& h : headers) {
                if (toLowerAscii(h.name) == "retry-after") {
                    if (auto s = parseSeconds(h.value)) {
                        wait = std::chrono::seconds(std::clamp<int64_t>(*s, 1, 24 * 3600));
                    }
                }
            }
            static const std::regex kDelay(R"re("retrydelay"\s*:\s*"(\d+)(?:\.\d+)?s")re");
            std::smatch m;
            if (std::regex_search(lower, m, kDelay)) {
                if (auto s = parseSeconds(m[1].str())) {
                    wait = std::chrono::seconds(std::clamp<int64_t>(*s, 1, 24 * 3600));
                }
            }
            return KeyFailure{wait, exhausted ? "HTTP 429: cuota o credito agotado" : "HTTP 429: limite de velocidad"};
        }
        case 400:
            if (contains(lower, "api key not valid") || contains(lower, "api_key_invalid"))
                return KeyFailure{30min, "HTTP 400: API key invalida"};
            if (contains(lower, "credit balance"))
                return KeyFailure{1h, "HTTP 400: saldo de credito insuficiente"};
            return std::nullopt;
        default:
            return std::nullopt;
    }
}

KeyRing::KeyRing(std::vector<std::string> labels,
                 std::vector<std::string> maskedPreviews,
                 Resolver resolve,
                 KeyStrategy strategy)
    : m_labels(std::move(labels)),
      m_resolve(std::move(resolve)),
      m_strategy(strategy),
      m_state(m_labels.size()) {
    for (size_t i = 0; i < m_labels.size(); ++i) {
        m_state[i].label = m_labels[i];
        if (i < maskedPreviews.size()) m_state[i].maskedPreview = maskedPreviews[i];
    }
}

void KeyRing::setStrategy(KeyStrategy s) {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_strategy = s;
}

std::optional<size_t> KeyRing::pick(int64_t nowMs,
                                    const std::vector<size_t>& exclude,
                                    std::string_view preferredLabel) {
    std::lock_guard<std::mutex> lk(m_mutex);
    const size_t n = m_labels.size();
    if (n == 0) return std::nullopt;
    auto isExcluded = [&](size_t i) {
        return std::find(exclude.begin(), exclude.end(), i) != exclude.end();
    };
    if (!preferredLabel.empty()) {
        for (size_t i = 0; i < n; ++i) {
            if (m_labels[i] == preferredLabel && !isExcluded(i) && m_state[i].cooldownUntilMs <= nowMs) {
                return i;
            }
        }
    }
    const size_t start = (m_strategy == KeyStrategy::RoundRobin) ? (m_next % n) : (m_preferred % n);
    for (size_t k = 0; k < n; ++k) {
        const size_t i = (start + k) % n;
        if (isExcluded(i) || m_state[i].cooldownUntilMs > nowMs) continue;
        if (m_strategy == KeyStrategy::RoundRobin) m_next = i + 1;
        return i;
    }
    // Todas en enfriamiento: elegir la que se recupera más pronto (nunca bloquear localmente una única llave).
    std::optional<size_t> best;
    for (size_t i = 0; i < n; ++i) {
        if (isExcluded(i)) continue;
        if (!best || m_state[i].cooldownUntilMs < m_state[*best].cooldownUntilMs) best = i;
    }
    return best;
}

bool KeyRing::resolveValue(size_t index, SecretValue& out, std::string* err) const {
    return m_resolve ? m_resolve(index, out, err) : false;
}

void KeyRing::reportSuccess(size_t index, int64_t nowMs) {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto& s = m_state.at(index);
    ++s.requests;
    s.cooldownUntilMs = 0;
    s.lastError.clear();
    s.lastSuccessMs = nowMs;
    m_preferred = index;
}

void KeyRing::reportFailure(size_t index, const KeyFailure& failure, int64_t nowMs) {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto& s = m_state.at(index);
    ++s.requests;
    ++s.failures;
    s.lastError = failure.reason;
    if (failure.cooldown.count() > 0) s.cooldownUntilMs = nowMs + failure.cooldown.count();
    if (m_preferred == index && !m_labels.empty()) m_preferred = (index + 1) % m_labels.size();
}

void KeyRing::recordAttempt(size_t index, int64_t nowMs) {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto& s = m_state.at(index);
    ++s.attempts;
    s.lastAttemptMs = nowMs;
}

void KeyRing::recordResponse(size_t index, int status) {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto& s = m_state.at(index);
    s.lastHttpStatus = status;
    if (status >= 400) ++s.httpFailures;
}

void KeyRing::recordTransportFailure(size_t index, bool cancelled) {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto& s = m_state.at(index);
    if (cancelled) ++s.cancellations;
    else ++s.transportFailures;
}

void KeyRing::resetCooldowns() {
    std::lock_guard<std::mutex> lk(m_mutex);
    for (auto& s : m_state) {
        s.cooldownUntilMs = 0;
        s.coolingDown = false;
        s.lastError.clear();
    }
}

std::vector<KeyStatus> KeyRing::status(int64_t nowMs) const {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto out = m_state;
    for (auto& s : out) s.coolingDown = (s.cooldownUntilMs > nowMs);
    return out;
}

KeyRotatingHttpClient::KeyRotatingHttpClient(IHttpTransport& inner,
                                             std::shared_ptr<KeyRing> ring,
                                             AuthHeaderSpec auth,
                                             RotateFn onRotate,
                                             std::string preferredLabel)
    : m_inner(inner),
      m_ring(std::move(ring)),
      m_auth(std::move(auth)),
      m_onRotate(std::move(onRotate)),
      m_preferredLabel(std::move(preferredLabel)) {}

HttpResponse KeyRotatingHttpClient::send(const HttpRequest& request) {
    if (!m_ring || m_ring->size() == 0) {
        return m_inner.send(request);
    }

    const std::string headerLower = toLowerAscii(m_auth.name);
    std::vector<size_t> tried;
    std::optional<size_t> previous;
    std::string previousReason;

    while (true) {
        auto idxOpt = m_ring->pick(nowEpochMs(), tried, m_preferredLabel);
        if (!idxOpt) {
            HttpResponse r;
            r.transportError = "No quedan API keys disponibles para este proveedor";
            return r;
        }
        const size_t idx = *idxOpt;
        if (previous && m_onRotate) {
            m_onRotate(m_ring->label(*previous), m_ring->label(idx), previousReason);
        }

        SecretValue secret;
        std::string secErr;
        if (!m_ring->resolveValue(idx, secret, &secErr) || secret.empty()) {
            m_ring->reportFailure(idx, KeyFailure{5min, "secreto no encontrado: " + secErr}, nowEpochMs());
            tried.push_back(idx);
            previous = idx;
            previousReason = "secret not found";
            if (tried.size() >= m_ring->size()) {
                HttpResponse r;
                r.transportError = "Ningun secreto valido encontrado en la boveda";
                return r;
            }
            continue;
        }

        HttpRequest attempt = request;
        bool replaced = false;
        for (auto& h : attempt.headers) {
            if (toLowerAscii(h.name) == headerLower) {
                h.value = m_auth.prefix + std::string(secret.reveal());
                replaced = true;
            }
        }
        if (!replaced && !m_auth.name.empty()) {
            attempt.headers.push_back({m_auth.name, m_auth.prefix + std::string(secret.reveal())});
        }
        m_lastUsedLabel = m_ring->label(idx);

        const bool isLast = (tried.size() + 1 >= m_ring->size());
        m_ring->recordAttempt(idx, nowEpochMs());
        HttpResponse resp = m_inner.send(attempt);
        // Borrar inmediatamente la cabecera con el secreto de la copia local de attempt
        for (auto& h : attempt.headers) {
            if (toLowerAscii(h.name) == headerLower && !h.value.empty()) {
#ifdef _WIN32
                SecureZeroMemory(h.value.data(), h.value.size());
#endif
                h.value.clear();
            }
        }

        if (!resp.transportOk) {
            m_ring->recordTransportFailure(idx, resp.cancelled);
            return resp; // Fallo de red/transporte: no castigar la llave
        }
        m_ring->recordResponse(idx, resp.status);

        if (resp.status >= 200 && resp.status < 300) {
            m_ring->reportSuccess(idx, nowEpochMs());
            return resp;
        }

        if (auto failure = classifyKeyFailure(resp.status, resp.headers, resp.body)) {
            m_ring->reportFailure(idx, *failure, nowEpochMs());
            if (isLast) {
                return resp; // Última llave: devolver respuesta real del proveedor sin alterarla
            }
            tried.push_back(idx);
            previous = idx;
            previousReason = failure->reason;
            continue;
        }

        // 400 por parámetro malo o 5xx: devolver tal cual sin rotar ni castigar la llave
        return resp;
    }
}

} // namespace lab::ai
