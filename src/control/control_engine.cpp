#include "control/control_engine.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numbers>
#include <numeric>
#include <sstream>

namespace lab::control {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;

bool isFiniteVal(double v) { return std::isfinite(v); }

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string fmtNum(double v) {
    if (!std::isfinite(v)) return "0";
    std::ostringstream oss;
    oss << std::setprecision(10) << v;
    return oss.str();
}

std::string vecToJson(const std::vector<double>& v) {
    std::ostringstream oss;
    oss << '[';
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i > 0) oss << ',';
        oss << fmtNum(v[i]);
    }
    oss << ']';
    return oss.str();
}

std::string complexVecToJson(const std::vector<std::complex<double>>& v) {
    std::ostringstream oss;
    oss << '[';
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "{\"re\":" << fmtNum(v[i].real()) << ",\"im\":" << fmtNum(v[i].imag()) << '}';
    }
    oss << ']';
    return oss.str();
}

// Resuelve autovalores de matriz 2x2 real [[a,b],[c,d]]
void eig2x2(double a, double b, double c, double d,
            std::complex<double>& l1, std::complex<double>& l2) {
    const double tr = a + d;
    const double det = a * d - b * c;
    const double disc = tr * tr - 4.0 * det;
    if (disc >= 0.0) {
        const double sd = std::sqrt(disc);
        l1 = {0.5 * (tr + sd), 0.0};
        l2 = {0.5 * (tr - sd), 0.0};
    } else {
        const double sd = std::sqrt(-disc);
        l1 = {0.5 * tr, 0.5 * sd};
        l2 = {0.5 * tr, -0.5 * sd};
    }
}

// Reducción de Householder a forma Hessenberg superior in-place
void toUpperHessenberg(Matrix& H) {
    const int n = H.rows;
    if (n <= 2) return;
    std::vector<double> v(static_cast<std::size_t>(n), 0.0);
    for (int k = 0; k < n - 2; ++k) {
        double norm2 = 0.0;
        for (int i = k + 1; i < n; ++i) {
            const double x = H.at(i, k);
            norm2 += x * x;
        }
        if (norm2 <= 1e-30) continue;
        const double norm = std::sqrt(norm2);
        const double x0 = H.at(k + 1, k);
        const double alpha = (x0 >= 0.0) ? -norm : norm;
        v[static_cast<std::size_t>(k + 1)] = x0 - alpha;
        for (int i = k + 2; i < n; ++i) v[static_cast<std::size_t>(i)] = H.at(i, k);

        double vTv = 0.0;
        for (int i = k + 1; i < n; ++i) vTv += v[static_cast<std::size_t>(i)] * v[static_cast<std::size_t>(i)];
        if (vTv <= 1e-30) continue;
        const double beta = 2.0 / vTv;

        // H = (I - beta v v^T) H
        for (int j = k; j < n; ++j) {
            double dot = 0.0;
            for (int i = k + 1; i < n; ++i) dot += v[static_cast<std::size_t>(i)] * H.at(i, j);
            const double scale = beta * dot;
            for (int i = k + 1; i < n; ++i) H.at(i, j) -= scale * v[static_cast<std::size_t>(i)];
        }
        // H = H (I - beta v v^T)
        for (int i = 0; i < n; ++i) {
            double dot = 0.0;
            for (int j = k + 1; j < n; ++j) dot += H.at(i, j) * v[static_cast<std::size_t>(j)];
            const double scale = beta * dot;
            for (int j = k + 1; j < n; ++j) H.at(i, j) -= scale * v[static_cast<std::size_t>(j)];
        }
        for (int i = k + 2; i < n; ++i) H.at(i, k) = 0.0;
    }
}

// Balanceo diagonal de Osborne/Parlett-Reinsch para estabilidad numérica QR
void balanceMatrix(Matrix& A) {
    const int n = A.rows;
    constexpr double radix = 2.0;
    const double sqrdx = radix * radix;
    bool converged = false;
    for (int iter = 0; iter < 60 && !converged; ++iter) {
        converged = true;
        for (int i = 0; i < n; ++i) {
            double r = 0.0, c = 0.0;
            for (int j = 0; j < n; ++j) {
                if (j == i) continue;
                c += std::abs(A.at(j, i));
                r += std::abs(A.at(i, j));
            }
            if (c == 0.0 || r == 0.0) continue;
            double g = r / radix;
            double f = 1.0;
            const double s = c + r;
            while (c < g) { f *= radix; c *= sqrdx; }
            g = r * radix;
            while (c > g) { f /= radix; c /= sqrdx; }
            if ((c + r) / f < 0.95 * s) {
                converged = false;
                const double invF = 1.0 / f;
                for (int j = 0; j < n; ++j) A.at(i, j) *= invF;
                for (int j = 0; j < n; ++j) A.at(j, i) *= f;
            }
        }
    }
}

// Algoritmo QR implícito de doble corrimiento de Francis sobre matriz Hessenberg superior
std::vector<std::complex<double>> francisQrEigenvalues(Matrix H) {
    const int n = H.rows;
    std::vector<std::complex<double>> eigs;
    if (n == 0) return eigs;
    if (n == 1) {
        eigs.emplace_back(H.at(0, 0), 0.0);
        return eigs;
    }
    if (n == 2) {
        std::complex<double> l1, l2;
        eig2x2(H.at(0, 0), H.at(0, 1), H.at(1, 0), H.at(1, 1), l1, l2);
        return {l1, l2};
    }

    balanceMatrix(H);
    toUpperHessenberg(H);

    double hNorm = H.frobeniusNorm();
    if (hNorm == 0.0) {
        eigs.assign(static_cast<std::size_t>(n), {0.0, 0.0});
        return eigs;
    }

    const double eps = std::numeric_limits<double>::epsilon();
    int hi = n - 1;
    int iter = 0;
    int totalIter = 0;
    const int maxTotalIter = 60 * n;

    while (hi >= 0 && totalIter < maxTotalIter) {
        if (hi == 0) {
            eigs.emplace_back(H.at(0, 0), 0.0);
            hi = -1;
            break;
        }
        // Encontrar bloque activo [lo..hi]
        int lo = hi;
        while (lo > 0) {
            double s = std::abs(H.at(lo - 1, lo - 1)) + std::abs(H.at(lo, lo));
            if (s == 0.0) s = hNorm;
            if (std::abs(H.at(lo, lo - 1)) <= eps * s) {
                H.at(lo, lo - 1) = 0.0;
                break;
            }
            --lo;
        }

        if (lo == hi) {
            eigs.emplace_back(H.at(hi, hi), 0.0);
            --hi;
            iter = 0;
            continue;
        }
        if (lo == hi - 1) {
            std::complex<double> l1, l2;
            eig2x2(H.at(hi - 1, hi - 1), H.at(hi - 1, hi),
                   H.at(hi, hi - 1), H.at(hi, hi), l1, l2);
            eigs.push_back(l1);
            eigs.push_back(l2);
            hi -= 2;
            iter = 0;
            continue;
        }

        ++iter;
        ++totalIter;

        // Corrimientos de Wilkinson o corrimiento excepcional cada 10 iteraciones
        double s = 0.0;
        double t = 0.0;
        if (iter % 10 == 0) {
            const double w = std::abs(H.at(hi, hi - 1)) + std::abs(H.at(hi - 1, hi - 2));
            s = 1.5 * w;
            t = 0.4375 * w * w;
        } else {
            const double h11 = H.at(hi - 1, hi - 1);
            const double h12 = H.at(hi - 1, hi);
            const double h21 = H.at(hi, hi - 1);
            const double h22 = H.at(hi, hi);
            s = h11 + h22;
            t = h11 * h22 - h12 * h21;
        }

        // Primera columna de M = H^2 - s H + t I
        int m = hi - 2;
        double p = 0.0, q = 0.0, r = 0.0;
        for (; m >= lo; --m) {
            const double h00 = H.at(m, m);
            const double h11 = H.at(m + 1, m + 1);
            const double h01 = H.at(m, m + 1);
            const double h10 = H.at(m + 1, m);
            const double h21 = H.at(m + 2, m + 1);
            p = (h00 * h00 - s * h00 + t) + h01 * h10;
            q = h10 * (h00 + h11 - s);
            r = h10 * h21;
            const double scale = std::abs(p) + std::abs(q) + std::abs(r);
            if (scale > 0.0) { p /= scale; q /= scale; r /= scale; }
            if (m == lo) break;
            const double lhs = std::abs(H.at(m, m - 1)) * (std::abs(q) + std::abs(r));
            const double rhs = eps * std::abs(p) *
                               (std::abs(H.at(m - 1, m - 1)) + std::abs(h00) + std::abs(h11));
            if (lhs <= rhs) break;
        }

        // Persecución de protuberancia (bulge chasing) con reflectores Householder 3x3 / 2x2
        for (int k = m; k <= hi - 1; ++k) {
            const bool last = (k == hi - 1);
            if (k > m) {
                p = H.at(k, k - 1);
                q = H.at(k + 1, k - 1);
                r = last ? 0.0 : H.at(k + 2, k - 1);
                const double scale = std::abs(p) + std::abs(q) + std::abs(r);
                if (scale == 0.0) continue;
                p /= scale; q /= scale; r /= scale;
            }
            double norm = std::sqrt(p * p + q * q + r * r);
            if (norm == 0.0) continue;
            if (p < 0.0) norm = -norm;
            const double v0 = p + norm;
            const double v1 = q;
            const double v2 = r;
            const double vTv = v0 * v0 + v1 * v1 + v2 * v2;
            if (vTv <= 1e-30) continue;
            const double beta = 2.0 / vTv;

            if (k > m) {
                H.at(k, k - 1) = -norm * (std::abs(H.at(k, k - 1)) + std::abs(H.at(k + 1, k - 1)) +
                                          (last ? 0.0 : std::abs(H.at(k + 2, k - 1))));
                H.at(k + 1, k - 1) = 0.0;
                if (!last) H.at(k + 2, k - 1) = 0.0;
            }

            // Aplicar por la izquierda en columnas j = k..hi
            for (int j = k; j <= hi; ++j) {
                double dot = v0 * H.at(k, j) + v1 * H.at(k + 1, j);
                if (!last) dot += v2 * H.at(k + 2, j);
                const double sc = beta * dot;
                H.at(k, j) -= sc * v0;
                H.at(k + 1, j) -= sc * v1;
                if (!last) H.at(k + 2, j) -= sc * v2;
            }
            // Aplicar por la derecha en filas i = lo..min(k+3, hi)
            const int rowEnd = std::min(k + 3, hi);
            for (int i = lo; i <= rowEnd; ++i) {
                double dot = v0 * H.at(i, k) + v1 * H.at(i, k + 1);
                if (!last) dot += v2 * H.at(i, k + 2);
                const double sc = beta * dot;
                H.at(i, k) -= sc * v0;
                H.at(i, k + 1) -= sc * v1;
                if (!last) H.at(i, k + 2) -= sc * v2;
            }
        }
    }

    // Si algún bloque residual no convergió, recoger diagonal
    while (hi >= 0) {
        eigs.emplace_back(H.at(hi, hi), 0.0);
        --hi;
    }

    // Limpiar ruido numérico imaginario diminuto y ordenar determinísticamente
    for (auto& z : eigs) {
        if (std::abs(z.imag()) < 1e-11 * std::max(1.0, std::abs(z.real()))) z = {z.real(), 0.0};
        if (std::abs(z.real()) < 1e-13) z = {0.0, z.imag()};
    }
    return eigs;
}

// Combinatorio n choose k
double binom(int n, int k) {
    if (k < 0 || k > n) return 0.0;
    if (k == 0 || k == n) return 1.0;
    k = std::min(k, n - k);
    double r = 1.0;
    for (int i = 1; i <= k; ++i) r = r * static_cast<double>(n - k + i) / static_cast<double>(i);
    return r;
}

} // namespace

// ============================================================================
// Matrix
// ============================================================================

Matrix Matrix::eye(int n) {
    Matrix m = zeros(n, n);
    for (int i = 0; i < n; ++i) m.at(i, i) = 1.0;
    return m;
}

Matrix Matrix::fromRows(const std::vector<std::vector<double>>& r) {
    if (r.empty() || r.front().empty()) return {};
    const int rows = static_cast<int>(r.size());
    const int cols = static_cast<int>(r.front().size());
    Matrix m(rows, cols, 0.0);
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < cols && j < static_cast<int>(r[static_cast<std::size_t>(i)].size()); ++j) {
            m.at(i, j) = r[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
        }
    }
    return m;
}

Matrix Matrix::columnVector(const std::vector<double>& v) {
    Matrix m(static_cast<int>(v.size()), 1, 0.0);
    for (int i = 0; i < m.rows; ++i) m.at(i, 0) = v[static_cast<std::size_t>(i)];
    return m;
}

Matrix Matrix::rowVector(const std::vector<double>& v) {
    Matrix m(1, static_cast<int>(v.size()), 0.0);
    for (int j = 0; j < m.cols; ++j) m.at(0, j) = v[static_cast<std::size_t>(j)];
    return m;
}

Matrix Matrix::transpose() const {
    Matrix t(cols, rows, 0.0);
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < cols; ++j) t.at(j, i) = at(i, j);
    }
    return t;
}

double Matrix::normInf() const {
    double best = 0.0;
    for (int i = 0; i < rows; ++i) {
        double s = 0.0;
        for (int j = 0; j < cols; ++j) s += std::abs(at(i, j));
        best = std::max(best, s);
    }
    return best;
}

double Matrix::frobeniusNorm() const {
    double s = 0.0;
    for (double v : data) s += v * v;
    return std::sqrt(s);
}

std::expected<double, std::string> Matrix::determinant() const {
    if (!isSquare()) return std::unexpected("La matriz no es cuadrada");
    const int n = rows;
    Matrix lu = *this;
    double det = 1.0;
    for (int k = 0; k < n; ++k) {
        int piv = k;
        double maxV = std::abs(lu.at(k, k));
        for (int i = k + 1; i < n; ++i) {
            if (std::abs(lu.at(i, k)) > maxV) {
                maxV = std::abs(lu.at(i, k));
                piv = i;
            }
        }
        if (maxV <= 1e-15) return 0.0;
        if (piv != k) {
            for (int j = k; j < n; ++j) std::swap(lu.at(k, j), lu.at(piv, j));
            det = -det;
        }
        const double diag = lu.at(k, k);
        det *= diag;
        for (int i = k + 1; i < n; ++i) {
            const double f = lu.at(i, k) / diag;
            for (int j = k + 1; j < n; ++j) lu.at(i, j) -= f * lu.at(k, j);
        }
    }
    return det;
}

std::expected<Matrix, std::string> Matrix::inverse() const {
    if (!isSquare()) return std::unexpected("La matriz no es cuadrada");
    const int n = rows;
    Matrix a = *this;
    Matrix inv = Matrix::eye(n);
    const double scale = std::max(1.0, normInf());
    const double eps = 1e-13 * scale;

    for (int col = 0; col < n; ++col) {
        int piv = col;
        double best = std::abs(a.at(col, col));
        for (int r = col + 1; r < n; ++r) {
            if (std::abs(a.at(r, col)) > best) {
                best = std::abs(a.at(r, col));
                piv = r;
            }
        }
        if (best <= eps) {
            return std::unexpected("Matriz singular o mal condicionada");
        }
        if (piv != col) {
            for (int j = 0; j < n; ++j) {
                std::swap(a.at(col, j), a.at(piv, j));
                std::swap(inv.at(col, j), inv.at(piv, j));
            }
        }
        const double diag = a.at(col, col);
        for (int j = 0; j < n; ++j) {
            a.at(col, j) /= diag;
            inv.at(col, j) /= diag;
        }
        for (int r = 0; r < n; ++r) {
            if (r == col) continue;
            const double factor = a.at(r, col);
            if (factor == 0.0) continue;
            for (int j = 0; j < n; ++j) {
                a.at(r, j) -= factor * a.at(col, j);
                inv.at(r, j) -= factor * inv.at(col, j);
            }
        }
    }
    return inv;
}

int Matrix::rank(double tol) const {
    if (empty()) return 0;
    Matrix m = *this;
    if (tol < 0.0) {
        tol = std::max(rows, cols) * std::numeric_limits<double>::epsilon() *
              std::max(1.0, frobeniusNorm()) * 1e3;
    }
    int r = 0;
    for (int col = 0; col < cols && r < rows; ++col) {
        int piv = r;
        double best = std::abs(m.at(r, col));
        for (int i = r + 1; i < rows; ++i) {
            if (std::abs(m.at(i, col)) > best) {
                best = std::abs(m.at(i, col));
                piv = i;
            }
        }
        if (best <= tol) continue;
        if (piv != r) {
            for (int j = col; j < cols; ++j) std::swap(m.at(r, j), m.at(piv, j));
        }
        const double diag = m.at(r, col);
        for (int i = r + 1; i < rows; ++i) {
            const double f = m.at(i, col) / diag;
            for (int j = col; j < cols; ++j) m.at(i, j) -= f * m.at(r, j);
        }
        ++r;
    }
    return r;
}

std::expected<Matrix, std::string> matAdd(const Matrix& a, const Matrix& b) {
    if (a.rows != b.rows || a.cols != b.cols) {
        return std::unexpected("Dimensiones incompatibles en suma de matrices");
    }
    Matrix out(a.rows, a.cols);
    for (std::size_t i = 0; i < a.data.size(); ++i) out.data[i] = a.data[i] + b.data[i];
    return out;
}

std::expected<Matrix, std::string> matSub(const Matrix& a, const Matrix& b) {
    if (a.rows != b.rows || a.cols != b.cols) {
        return std::unexpected("Dimensiones incompatibles en resta de matrices");
    }
    Matrix out(a.rows, a.cols);
    for (std::size_t i = 0; i < a.data.size(); ++i) out.data[i] = a.data[i] - b.data[i];
    return out;
}

std::expected<Matrix, std::string> matMul(const Matrix& a, const Matrix& b) {
    if (a.cols != b.rows) {
        return std::unexpected("Dimensiones incompatibles en multiplicacion de matrices");
    }
    Matrix out(a.rows, b.cols, 0.0);
    for (int i = 0; i < a.rows; ++i) {
        for (int k = 0; k < a.cols; ++k) {
            const double aik = a.at(i, k);
            if (aik == 0.0) continue;
            for (int j = 0; j < b.cols; ++j) {
                out.at(i, j) += aik * b.at(k, j);
            }
        }
    }
    return out;
}

Matrix matScale(const Matrix& a, double k) {
    Matrix out = a;
    for (double& v : out.data) v *= k;
    return out;
}

std::expected<Matrix, std::string> matExpm(const Matrix& a) {
    if (!a.isSquare()) return std::unexpected("expm requiere matriz cuadrada");
    const int n = a.rows;
    const double norm = a.normInf();
    int s = 0;
    if (norm > 0.5) {
        s = std::max(0, static_cast<int>(std::ceil(std::log2(norm / 0.5))));
        if (s > 30) s = 30;
    }
    const double scale = std::ldexp(1.0, -s);
    const Matrix A = matScale(a, scale);
    const Matrix I = Matrix::eye(n);
    const auto A2r = matMul(A, A);
    if (!A2r) return std::unexpected(A2r.error());
    const Matrix A2 = *A2r;
    const Matrix A4 = *matMul(A2, A2);
    const Matrix A6 = *matMul(A4, A2);

    // Coeficientes Padé [6/6] exactos: b = [1, 1/2, 5/44, 1/66, 1/792, 1/15840, 1/665280]
    constexpr double b0 = 1.0;
    constexpr double b1 = 0.5;
    constexpr double b2 = 5.0 / 44.0;
    constexpr double b3 = 1.0 / 66.0;
    constexpr double b4 = 1.0 / 792.0;
    constexpr double b5 = 1.0 / 15840.0;
    constexpr double b6 = 1.0 / 665280.0;

    // U = A * (b1*I + b3*A2 + b5*A4)
    // V = b0*I + b2*A2 + b4*A4 + b6*A6
    Matrix Uinner(n, n, 0.0);
    Matrix V(n, n, 0.0);
    for (std::size_t i = 0; i < I.data.size(); ++i) {
        Uinner.data[i] = b1 * I.data[i] + b3 * A2.data[i] + b5 * A4.data[i];
        V.data[i] = b0 * I.data[i] + b2 * A2.data[i] + b4 * A4.data[i] + b6 * A6.data[i];
    }
    const Matrix U = *matMul(A, Uinner);
    const Matrix N = *matAdd(V, U);
    const Matrix D = *matSub(V, U);
    const auto Dinv = D.inverse();
    if (!Dinv) return std::unexpected("Fallo al invertir denominador Pade en expm");
    Matrix R = *matMul(*Dinv, N);
    for (int k = 0; k < s; ++k) R = *matMul(R, R);
    return R;
}

std::expected<std::vector<std::complex<double>>, std::string> matrixEigenvalues(const Matrix& a) {
    if (!a.isSquare()) return std::unexpected("Se requiere matriz cuadrada para autovalores");
    for (double v : a.data) {
        if (!isFiniteVal(v)) return std::unexpected("La matriz contiene valores no finitos");
    }
    return francisQrEigenvalues(a);
}

// ============================================================================
// Polinomios
// ============================================================================

std::vector<double> polyTrim(const std::vector<double>& p, double eps) {
    if (p.empty()) return {0.0};
    double maxAbs = 0.0;
    for (double v : p) maxAbs = std::max(maxAbs, std::abs(v));
    const double thr = eps * std::max(1.0, maxAbs);
    std::size_t idx = 0;
    while (idx + 1 < p.size() && std::abs(p[idx]) <= thr) ++idx;
    return std::vector<double>(p.begin() + static_cast<std::ptrdiff_t>(idx), p.end());
}

std::vector<double> polyAdd(const std::vector<double>& a, const std::vector<double>& b) {
    const std::size_t n = std::max(a.size(), b.size());
    std::vector<double> out(n, 0.0);
    for (std::size_t i = 0; i < a.size(); ++i) out[n - a.size() + i] += a[i];
    for (std::size_t i = 0; i < b.size(); ++i) out[n - b.size() + i] += b[i];
    return polyTrim(out);
}

std::vector<double> polySub(const std::vector<double>& a, const std::vector<double>& b) {
    const std::size_t n = std::max(a.size(), b.size());
    std::vector<double> out(n, 0.0);
    for (std::size_t i = 0; i < a.size(); ++i) out[n - a.size() + i] += a[i];
    for (std::size_t i = 0; i < b.size(); ++i) out[n - b.size() + i] -= b[i];
    return polyTrim(out);
}

std::vector<double> polyMul(const std::vector<double>& a, const std::vector<double>& b) {
    if (a.empty() || b.empty()) return {0.0};
    std::vector<double> out(a.size() + b.size() - 1, 0.0);
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t j = 0; j < b.size(); ++j) {
            out[i + j] += a[i] * b[j];
        }
    }
    return polyTrim(out);
}

std::vector<double> polyScale(const std::vector<double>& a, double k) {
    std::vector<double> out = a;
    for (double& v : out) v *= k;
    return polyTrim(out);
}

std::vector<double> polyFromRoots(const std::vector<std::complex<double>>& roots) {
    std::vector<std::complex<double>> c = {{1.0, 0.0}};
    for (const auto& r : roots) {
        std::vector<std::complex<double>> next(c.size() + 1, {0.0, 0.0});
        for (std::size_t i = 0; i < c.size(); ++i) {
            next[i] += c[i];
            next[i + 1] -= c[i] * r;
        }
        c = std::move(next);
    }
    std::vector<double> realPoly(c.size(), 0.0);
    for (std::size_t i = 0; i < c.size(); ++i) realPoly[i] = c[i].real();
    return polyTrim(realPoly);
}

std::complex<double> polyEval(const std::vector<double>& p, std::complex<double> z) {
    std::complex<double> acc{0.0, 0.0};
    for (double c : p) acc = acc * z + c;
    return acc;
}

std::vector<std::complex<double>> polyRoots(const std::vector<double>& rawP) {
    auto p = polyTrim(rawP);
    if (p.size() <= 1) return {};
    const double lead = p[0];
    if (std::abs(lead) <= 1e-30) return {};
    for (double& c : p) c /= lead;

    // Extraer raíces exactamente en cero
    std::vector<std::complex<double>> roots;
    while (p.size() > 1 && std::abs(p.back()) <= 1e-15) {
        roots.emplace_back(0.0, 0.0);
        p.pop_back();
    }
    const int deg = static_cast<int>(p.size()) - 1;
    if (deg <= 0) return roots;
    if (deg == 1) {
        roots.emplace_back(-p[1], 0.0);
        return roots;
    }
    if (deg == 2) {
        std::complex<double> r1, r2;
        eig2x2(0.0, 1.0, -p[2], -p[1], r1, r2);
        roots.push_back(r1);
        roots.push_back(r2);
        return roots;
    }

    // Matriz compañera (forma Frobenius superior) + Francis QR (robusto incluso para raíces múltiples)
    Matrix comp(deg, deg, 0.0);
    for (int i = 0; i < deg - 1; ++i) comp.at(i + 1, i) = 1.0;
    for (int i = 0; i < deg; ++i) comp.at(i, deg - 1) = -p[static_cast<std::size_t>(deg - i)];

    auto eigs = francisQrEigenvalues(comp);
    // Refinamiento rápido de Aberth-Ehrlich para raíces simples (precisión ~1e-14)
    std::vector<double> dp(static_cast<std::size_t>(deg), 0.0);
    for (int i = 0; i < deg; ++i) dp[static_cast<std::size_t>(i)] = p[static_cast<std::size_t>(i)] * static_cast<double>(deg - i);

    for (int it = 0; it < 12; ++it) {
        double maxStep = 0.0;
        for (int i = 0; i < deg; ++i) {
            const auto zi = eigs[static_cast<std::size_t>(i)];
            const auto pz = polyEval(p, zi);
            if (std::abs(pz) < 1e-15) continue;
            const auto dpz = polyEval(dp, zi);
            if (std::abs(dpz) < 1e-14) continue;
            const auto newton = pz / dpz;
            std::complex<double> sum{0.0, 0.0};
            for (int j = 0; j < deg; ++j) {
                if (j == i) continue;
                const auto diff = zi - eigs[static_cast<std::size_t>(j)];
                if (std::abs(diff) > 1e-14) sum += 1.0 / diff;
            }
            const auto denom = 1.0 - newton * sum;
            if (std::abs(denom) > 1e-14) {
                const auto delta = newton / denom;
                if (std::abs(delta) < 1.0) {
                    eigs[static_cast<std::size_t>(i)] -= delta;
                    maxStep = std::max(maxStep, std::abs(delta));
                }
            }
        }
        if (maxStep < 1e-13) break;
    }

    for (auto& z : eigs) {
        if (std::abs(z.imag()) < 1e-10 * std::max(1.0, std::abs(z.real()))) z = {z.real(), 0.0};
        roots.push_back(z);
    }
    return roots;
}

// ============================================================================
// TransferFunction
// ============================================================================

bool TransferFunction::isValid() const {
    if (num.empty() || den.empty() || !isFiniteVal(ts)) return false;
    for (double v : num) if (!isFiniteVal(v)) return false;
    for (double v : den) if (!isFiniteVal(v)) return false;
    auto d = polyTrim(den);
    return !d.empty() && std::abs(d[0]) > 1e-15;
}

bool TransferFunction::isProper() const {
    if (!isValid()) return false;
    auto n = polyTrim(num);
    auto d = polyTrim(den);
    return n.size() <= d.size();
}

bool TransferFunction::isStrictlyProper() const {
    if (!isValid()) return false;
    auto n = polyTrim(num);
    auto d = polyTrim(den);
    if (n.size() == 1 && std::abs(n[0]) <= 1e-15) return true;
    return n.size() < d.size();
}

int TransferFunction::order() const {
    auto d = polyTrim(den);
    return d.empty() ? 0 : static_cast<int>(d.size()) - 1;
}

TransferFunction TransferFunction::normalized() const {
    TransferFunction g;
    g.ts = ts;
    g.num = polyTrim(num);
    g.den = polyTrim(den);
    if (!g.den.empty() && std::abs(g.den[0]) > 1e-15) {
        const double lead = g.den[0];
        for (double& c : g.num) c /= lead;
        for (double& c : g.den) c /= lead;
    }
    return g;
}

std::complex<double> TransferFunction::eval(std::complex<double> sOrZ) const {
    return polyEval(num, sOrZ) / polyEval(den, sOrZ);
}

std::string TransferFunction::toString() const {
    const auto g = normalized();
    const char var = isDiscrete() ? 'z' : 's';
    auto fmtPoly = [var](const std::vector<double>& p) {
        std::ostringstream oss;
        bool first = true;
        const int deg = static_cast<int>(p.size()) - 1;
        for (int i = 0; i <= deg; ++i) {
            const double c = p[static_cast<std::size_t>(i)];
            if (std::abs(c) < 1e-12 && !(first && i == deg)) continue;
            if (!first) oss << (c >= 0.0 ? " + " : " - ");
            else if (c < 0.0) oss << "-";
            first = false;
            const int pow = deg - i;
            const double ac = std::abs(c);
            if (pow == 0 || std::abs(ac - 1.0) > 1e-9) oss << std::setprecision(6) << ac;
            if (pow == 1) oss << var;
            else if (pow > 1) oss << var << "^" << pow;
        }
        return first ? std::string("0") : oss.str();
    };
    std::ostringstream oss;
    oss << "(" << fmtPoly(g.num) << ") / (" << fmtPoly(g.den) << ")";
    if (ts > 0.0) oss << "  [Ts=" << ts << " s]";
    else if (ts < 0.0) oss << "  [discrete]";
    return oss.str();
}

TransferFunction tfVariableS() { return {{1.0, 0.0}, {1.0}, 0.0}; }
TransferFunction tfVariableZ(double ts) { return {{1.0, 0.0}, {1.0}, ts}; }

std::expected<TransferFunction, std::string> tfScale(const TransferFunction& g, double k) {
    if (!g.isValid()) return std::unexpected("Funcion de transferencia invalida");
    TransferFunction out = g;
    out.num = polyScale(g.num, k);
    return out.normalized();
}

std::expected<TransferFunction, std::string> tfSeries(const TransferFunction& a, const TransferFunction& b) {
    if (!a.isValid() || !b.isValid()) return std::unexpected("Funcion de transferencia invalida en serie");
    if (a.isDiscrete() != b.isDiscrete()) return std::unexpected("No se puede combinar sistema continuo y discreto");
    TransferFunction out;
    out.num = polyMul(a.num, b.num);
    out.den = polyMul(a.den, b.den);
    out.ts = (a.ts != 0.0) ? a.ts : b.ts;
    return out.normalized();
}

std::expected<TransferFunction, std::string> tfParallel(const TransferFunction& a, const TransferFunction& b) {
    if (!a.isValid() || !b.isValid()) return std::unexpected("Funcion de transferencia invalida en paralelo");
    if (a.isDiscrete() != b.isDiscrete()) return std::unexpected("No se puede sumar sistema continuo y discreto");
    TransferFunction out;
    out.num = polyAdd(polyMul(a.num, b.den), polyMul(b.num, a.den));
    out.den = polyMul(a.den, b.den);
    out.ts = (a.ts != 0.0) ? a.ts : b.ts;
    return out.normalized();
}

std::expected<TransferFunction, std::string> tfDivide(const TransferFunction& a, const TransferFunction& b) {
    if (!a.isValid() || !b.isValid()) return std::unexpected("Funcion de transferencia invalida en division");
    auto bn = polyTrim(b.num);
    if (bn.size() == 1 && std::abs(bn[0]) <= 1e-15) return std::unexpected("Division por funcion de transferencia nula");
    TransferFunction invB{b.den, b.num, b.ts};
    return tfSeries(a, invB);
}

std::expected<TransferFunction, std::string> tfFeedback(const TransferFunction& g,
                                                        const TransferFunction& h,
                                                        double feedbackSign) {
    if (!g.isValid() || !h.isValid()) return std::unexpected("Funcion de transferencia invalida en feedback");
    if (g.isDiscrete() != h.isDiscrete()) return std::unexpected("Incompatibilidad continuo/discreto en feedback");
    // T = G / (1 - sign*G*H) = (Ng*Dh) / (Dg*Dh - sign*Ng*Nh)
    const auto numT = polyMul(g.num, h.den);
    const auto dgd = polyMul(g.den, h.den);
    const auto ngn = polyScale(polyMul(g.num, h.num), feedbackSign);
    const auto denT = polySub(dgd, ngn);
    TransferFunction out{numT, denT, g.ts != 0.0 ? g.ts : h.ts};
    if (!out.isValid()) return std::unexpected("Lazo algebraico singular en feedback");
    return out.normalized();
}

std::expected<TransferFunction, std::string> c2dZOH(const TransferFunction& g, double ts) {
    if (!g.isValid()) return std::unexpected("Funcion de transferencia invalida para c2dZOH");
    if (g.isDiscrete()) return std::unexpected("El sistema ya es discreto");
    if (!g.isProper()) return std::unexpected("c2dZOH requiere funcion de transferencia propia");
    if (ts <= 0.0 || !isFiniteVal(ts)) return std::unexpected("Periodo de muestreo Ts debe ser positivo");

    const auto ssExp = tfToStateSpace(g);
    if (!ssExp) return std::unexpected(ssExp.error());
    const auto& ss = *ssExp;
    const int n = ss.stateDim();
    if (n == 0) {
        return TransferFunction{{ss.D.at(0, 0)}, {1.0}, ts};
    }

    // Matriz aumentada M = [[A*Ts, B*Ts], [0, 0]]
    Matrix M = Matrix::zeros(n + 1, n + 1);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) M.at(i, j) = ss.A.at(i, j) * ts;
        M.at(i, n) = ss.B.at(i, 0) * ts;
    }
    const auto E = matExpm(M);
    if (!E) return std::unexpected(E.error());

    StateSpace ssd;
    ssd.A = Matrix::zeros(n, n);
    ssd.B = Matrix::zeros(n, 1);
    ssd.C = ss.C;
    ssd.D = ss.D;
    ssd.ts = ts;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) ssd.A.at(i, j) = E->at(i, j);
        ssd.B.at(i, 0) = E->at(i, n);
    }
    return stateSpaceToTf(ssd);
}

std::expected<TransferFunction, std::string> c2dTustin(const TransferFunction& g, double ts) {
    if (!g.isValid()) return std::unexpected("Funcion de transferencia invalida para c2dTustin");
    if (g.isDiscrete()) return std::unexpected("El sistema ya es discreto");
    if (!g.isProper()) return std::unexpected("c2dTustin requiere funcion de transferencia propia");
    if (ts <= 0.0 || !isFiniteVal(ts)) return std::unexpected("Periodo de muestreo Ts debe ser positivo");

    const auto gn = g.normalized();
    const int n = static_cast<int>(gn.den.size()) - 1;
    const int m = static_cast<int>(gn.num.size()) - 1;
    const double alpha = 2.0 / ts;

    // Precalcular potencias de (z - 1) y (z + 1)
    auto polyPow = [](const std::vector<double>& base, int exp) {
        std::vector<double> res = {1.0};
        for (int i = 0; i < exp; ++i) res = polyMul(res, base);
        return res;
    };

    std::vector<double> numZ = {0.0};
    for (int i = 0; i <= m; ++i) {
        const int powS = m - i;
        const double coef = gn.num[static_cast<std::size_t>(i)] * std::pow(alpha, powS);
        const auto term = polyScale(polyMul(polyPow({1.0, -1.0}, powS), polyPow({1.0, 1.0}, n - powS)), coef);
        numZ = polyAdd(numZ, term);
    }
    std::vector<double> denZ = {0.0};
    for (int i = 0; i <= n; ++i) {
        const int powS = n - i;
        const double coef = gn.den[static_cast<std::size_t>(i)] * std::pow(alpha, powS);
        const auto term = polyScale(polyMul(polyPow({1.0, -1.0}, powS), polyPow({1.0, 1.0}, n - powS)), coef);
        denZ = polyAdd(denZ, term);
    }
    TransferFunction out{numZ, denZ, ts};
    if (!out.isValid()) return std::unexpected("Resultado Tustin singular");
    return out.normalized();
}

// ============================================================================
// StateSpace
// ============================================================================

bool StateSpace::isValid() const {
    const auto validMatrix = [](const Matrix& mat) {
        return mat.rows >= 0 && mat.cols >= 0 &&
               mat.data.size() == static_cast<std::size_t>(mat.rows) * static_cast<std::size_t>(mat.cols) &&
               std::all_of(mat.data.begin(), mat.data.end(), isFiniteVal);
    };
    if (!isFiniteVal(ts) || A.rows != A.cols || !validMatrix(A) || !validMatrix(B) ||
        !validMatrix(C) || !validMatrix(D)) return false;
    const int n = A.rows;
    if (n == 0) return !D.empty() && B.rows == 0 && C.cols == 0 &&
        (B.cols == 0 || B.cols == D.cols) && (C.rows == 0 || C.rows == D.rows);
    if (B.rows != n || B.cols <= 0) return false;
    if (C.cols != n || C.rows <= 0) return false;
    if (D.rows != C.rows || D.cols != B.cols) return false;
    return true;
}

std::expected<StateSpace, std::string> tfToStateSpace(const TransferFunction& rawG) {
    if (!rawG.isValid()) return std::unexpected("Funcion de transferencia invalida");
    if (!rawG.isProper()) return std::unexpected("Funcion de transferencia impropia (grado num > grado den)");
    const auto g = rawG.normalized();
    const int n = static_cast<int>(g.den.size()) - 1;

    StateSpace ss;
    ss.ts = g.ts;
    if (n == 0) {
        ss.A = Matrix();
        ss.B = Matrix();
        ss.C = Matrix();
        ss.D = Matrix(1, 1, g.num.empty() ? 0.0 : g.num[0]);
        return ss;
    }

    // Alinear numerador al tamaño n+1: b[0]*s^n + b[1]*s^(n-1) + ... + b[n]
    std::vector<double> b(static_cast<std::size_t>(n + 1), 0.0);
    const std::size_t offset = static_cast<std::size_t>(n + 1) - g.num.size();
    for (std::size_t i = 0; i < g.num.size(); ++i) b[offset + i] = g.num[i];
    const double d0 = b[0];

    // Forma canónica controlable:
    // x1' = x2, ..., xn' = -a_n x1 - ... - a_1 xn + u
    // y = sum_{k=0}^{n-1} (b_{n-k} - a_{n-k}*d0) x_{k+1} + d0*u
    ss.A = Matrix::zeros(n, n);
    ss.B = Matrix::zeros(n, 1);
    ss.C = Matrix::zeros(1, n);
    ss.D = Matrix(1, 1, d0);
    for (int i = 0; i < n - 1; ++i) ss.A.at(i, i + 1) = 1.0;
    for (int j = 0; j < n; ++j) {
        // g.den[n - j] es el coeficiente de s^j
        ss.A.at(n - 1, j) = -g.den[static_cast<std::size_t>(n - j)];
        ss.C.at(0, j) = b[static_cast<std::size_t>(n - j)] - g.den[static_cast<std::size_t>(n - j)] * d0;
    }
    ss.B.at(n - 1, 0) = 1.0;
    return ss;
}

std::expected<TransferFunction, std::string> stateSpaceToTf(const StateSpace& ss) {
    if (!ss.isValid()) return std::unexpected("Espacio de estados invalido");
    if (ss.inputDim() != 1 || ss.outputDim() != 1) {
        return std::unexpected("stateSpaceToTf requiere sistema SISO");
    }
    const int n = ss.stateDim();
    if (n == 0) {
        return TransferFunction{{ss.D.at(0, 0)}, {1.0}, ss.ts};
    }

    // Algoritmo de Faddeev-LeVerrier:
    // det(sI - A) = s^n + c_1 s^(n-1) + ... + c_n
    // adj(sI - A) = M_1 s^(n-1) + M_2 s^(n-2) + ... + M_n
    std::vector<double> den(static_cast<std::size_t>(n + 1), 0.0);
    std::vector<double> num(static_cast<std::size_t>(n + 1), 0.0);
    den[0] = 1.0;

    Matrix M = Matrix::eye(n);
    for (int k = 1; k <= n; ++k) {
        // Contribución al numerador de C * M_k * B (coeficiente de s^(n-k))
        const auto cm = *matMul(ss.C, M);
        const auto cmb = *matMul(cm, ss.B);
        num[static_cast<std::size_t>(k)] = cmb.at(0, 0);

        const auto AM = *matMul(ss.A, M);
        double trace = 0.0;
        for (int i = 0; i < n; ++i) trace += AM.at(i, i);
        const double ck = -trace / static_cast<double>(k);
        den[static_cast<std::size_t>(k)] = ck;

        // M_{k+1} = A * M_k + c_k * I
        M = AM;
        for (int i = 0; i < n; ++i) M.at(i, i) += ck;
    }

    // Sumar D * den(s)
    const double d0 = ss.D.at(0, 0);
    for (int k = 0; k <= n; ++k) num[static_cast<std::size_t>(k)] += d0 * den[static_cast<std::size_t>(k)];

    TransferFunction tf{polyTrim(num), polyTrim(den), ss.ts};
    return tf.normalized();
}

std::expected<Matrix, std::string> controllabilityMatrix(const Matrix& A, const Matrix& B) {
    if (!A.isSquare() || B.rows != A.rows || B.cols <= 0) {
        return std::unexpected("Dimensiones invalidas para matriz de controlabilidad");
    }
    const int n = A.rows;
    const int m = B.cols;
    Matrix C(n, n * m, 0.0);
    Matrix cur = B;
    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < m; ++j) C.at(i, k * m + j) = cur.at(i, j);
        }
        if (k + 1 < n) cur = *matMul(A, cur);
    }
    return C;
}

std::expected<Matrix, std::string> observabilityMatrix(const Matrix& A, const Matrix& C) {
    if (!A.isSquare() || C.cols != A.rows || C.rows <= 0) {
        return std::unexpected("Dimensiones invalidas para matriz de observabilidad");
    }
    const int n = A.rows;
    const int p = C.rows;
    Matrix O(n * p, n, 0.0);
    Matrix cur = C;
    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < p; ++i) {
            for (int j = 0; j < n; ++j) O.at(k * p + i, j) = cur.at(i, j);
        }
        if (k + 1 < n) cur = *matMul(cur, A);
    }
    return O;
}

std::expected<Matrix, std::string> placePolesAckermann(const Matrix& A,
                                                       const Matrix& B,
                                                       const std::vector<std::complex<double>>& desiredPoles) {
    if (!A.isSquare() || B.rows != A.rows || B.cols != 1) {
        return std::unexpected("Ackermann requiere matriz A cuadrada y vector B de una sola entrada");
    }
    const int n = A.rows;
    if (static_cast<int>(desiredPoles.size()) != n) {
        return std::unexpected("El numero de polos deseados debe coincidir con el orden del sistema");
    }
    const auto CoExp = controllabilityMatrix(A, B);
    if (!CoExp) return std::unexpected(CoExp.error());
    if (CoExp->rank() < n) {
        return std::unexpected("Sistema no controlable: la matriz de controlabilidad es singular");
    }
    const auto CoInv = CoExp->inverse();
    if (!CoInv) return std::unexpected("Sistema no controlable: " + CoInv.error());

    // phi(s) = prod (s - p_i) = s^n + alpha_1 s^(n-1) + ... + alpha_n
    const auto phi = polyFromRoots(desiredPoles);
    if (static_cast<int>(phi.size()) != n + 1) {
        return std::unexpected("Error al construir polinomio caracteristico deseado");
    }

    // Evaluar phi(A) mediante regla de Horner
    Matrix phiA = matScale(Matrix::eye(n), phi[0]);
    for (int k = 1; k <= n; ++k) {
        phiA = *matMul(phiA, A);
        for (int i = 0; i < n; ++i) phiA.at(i, i) += phi[static_cast<std::size_t>(k)];
    }

    Matrix eLast = Matrix::zeros(1, n);
    eLast.at(0, n - 1) = 1.0;
    const auto row = *matMul(eLast, *CoInv);
    return matMul(row, phiA);
}

// ============================================================================
// StepInfo & Time-Domain Simulation
// ============================================================================

StepInfo computeStepInfo(const std::vector<double>& t,
                         const std::vector<double>& y,
                         double targetRef,
                         double settlingFraction) {
    StepInfo info;
    if (t.size() < 2 || t.size() != y.size()) {
        info.stable = false;
        return info;
    }

    // Verificar valores finitos y detectar divergencia
    double maxAbs = 0.0;
    for (double v : y) {
        if (!isFiniteVal(v)) {
            info.stable = false;
            return info;
        }
        maxAbs = std::max(maxAbs, std::abs(v));
    }
    if (maxAbs > 1e9) {
        info.stable = false;
        info.peak = maxAbs;
        return info;
    }

    const std::size_t n = y.size();
    const double y0 = y.front();
    // Promedio de la cola final (último 5% o 1 muestra final) para estimar y_ss
    const std::size_t tailCount = std::max<std::size_t>(1, n / 25);
    double yTail = 0.0;
    for (std::size_t i = n - tailCount; i < n; ++i) yTail += y[i];
    yTail /= static_cast<double>(tailCount);
    const double yFinal = y.back();
    const double yss = yFinal;
    info.steadyState = yss;
    info.steadyStateError = targetRef - yss;

    // Verificar si la cola sigue creciendo fuertemente (inestabilidad)
    double tailSpread = 0.0;
    for (std::size_t i = n - tailCount; i < n; ++i) {
        tailSpread = std::max(tailSpread, std::abs(y[i] - yTail));
    }
    if (tailSpread > 0.25 * std::max(1.0, std::abs(yTail)) && std::abs(yFinal) > 5.0 * std::max(1.0, std::abs(targetRef))) {
        info.stable = false;
    }

    // Pico absoluto y tiempo pico
    std::size_t peakIdx = 0;
    double bestAbs = std::abs(y[0]);
    for (std::size_t i = 1; i < n; ++i) {
        if (std::abs(y[i]) > bestAbs) {
            bestAbs = std::abs(y[i]);
            peakIdx = i;
        }
    }
    info.peak = y[peakIdx];
    info.peakTime = t[peakIdx];

    const double span = yss - y0;
    const double absSpan = std::abs(span);
    if (absSpan > 1e-12) {
        const double dir = (span >= 0.0) ? 1.0 : -1.0;
        const double l10 = y0 + 0.1 * span;
        const double l90 = y0 + 0.9 * span;
        double t10 = t.front();
        double t90 = t.back();
        bool found10 = false;
        bool found90 = false;

        for (std::size_t i = 1; i < n; ++i) {
            if (!found10 && dir * (y[i] - l10) >= 0.0) {
                const double dy = y[i] - y[i - 1];
                const double frac = (std::abs(dy) > 1e-15) ? std::clamp((l10 - y[i - 1]) / dy, 0.0, 1.0) : 0.0;
                t10 = t[i - 1] + frac * (t[i] - t[i - 1]);
                found10 = true;
            }
            if (found10 && !found90 && dir * (y[i] - l90) >= 0.0) {
                const double dy = y[i] - y[i - 1];
                const double frac = (std::abs(dy) > 1e-15) ? std::clamp((l90 - y[i - 1]) / dy, 0.0, 1.0) : 0.0;
                t90 = t[i - 1] + frac * (t[i] - t[i - 1]);
                found90 = true;
                break;
            }
        }
        info.riseTime = (found10 && found90 && t90 >= t10) ? (t90 - t10) : 0.0;

        // Sobrepaso y subpaso
        double maxExcursion = 0.0;
        double minExcursion = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double signedFromFinal = dir * (y[i] - yss);
            maxExcursion = std::max(maxExcursion, signedFromFinal);
            const double signedFromStart = dir * (y[i] - y0);
            if (signedFromStart < 0.0) minExcursion = std::max(minExcursion, -signedFromStart);
        }
        info.overshootPct = (maxExcursion > 0.0) ? (100.0 * maxExcursion / absSpan) : 0.0;
        info.undershootPct = (minExcursion > 0.0) ? (100.0 * minExcursion / absSpan) : 0.0;

        // Tiempo de asentamiento (último instante fuera de banda ±settlingFraction * |span|)
        const double band = settlingFraction * absSpan;
        std::size_t lastOut = 0;
        bool everOut = false;
        for (std::size_t i = n; i-- > 0;) {
            if (std::abs(y[i] - yss) > band) {
                lastOut = i;
                everOut = true;
                break;
            }
        }
        if (everOut) {
            if (lastOut + 1 < n) {
                const double d0 = std::abs(y[lastOut] - yss);
                const double d1 = std::abs(y[lastOut + 1] - yss);
                const double frac = (std::abs(d0 - d1) > 1e-15) ? std::clamp((d0 - band) / (d0 - d1), 0.0, 1.0) : 1.0;
                info.settlingTime = t[lastOut] + frac * (t[lastOut + 1] - t[lastOut]);
            } else {
                info.settlingTime = t.back();
            }
        }

        // SettlingMin / SettlingMax desde que cruza t90
        double sMin = std::numeric_limits<double>::infinity();
        double sMax = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < n; ++i) {
            if (t[i] >= t90) {
                sMin = std::min(sMin, y[i]);
                sMax = std::max(sMax, y[i]);
            }
        }
        if (std::isfinite(sMin)) info.settlingMin = sMin;
        if (std::isfinite(sMax)) info.settlingMax = sMax;
    }

    return info;
}

std::expected<std::vector<double>, std::string> responseTimes(
    double tEnd, double period, int maxIntervals, bool discrete) {
    if (!isFiniteVal(tEnd) || !isFiniteVal(period) || tEnd <= 0.0 || period <= 0.0 ||
        maxIntervals < 1 || maxIntervals > 25000) {
        return std::unexpected("Horizonte o periodo de muestreo invalido");
    }
    // 0.3 / 0.1 puede caer a un lado del entero y 0.07 / 0.01 al otro.
    const double ratio = tEnd / period;
    const double nearest = std::round(ratio);
    const bool onTick = nearest >= 1.0 &&
        std::abs(ratio - nearest) <= 8.0 * std::numeric_limits<double>::epsilon() * ratio;
    const double intervals = onTick ? nearest : (discrete ? std::floor(ratio) : std::max(1.0, std::ceil(ratio)));
    if (!isFiniteVal(intervals) || intervals > maxIntervals) {
        return std::unexpected("El horizonte supera el limite de intervalos: " + std::to_string(maxIntervals));
    }
    const int count = static_cast<int>(intervals);
    std::vector<double> grid(static_cast<std::size_t>(count + 1), 0.0);
    for (int i = 1; i <= count; ++i) {
        const double t = (i == count && (onTick || !discrete)) ? tEnd : i * period;
        if (t > tEnd || t <= grid[i - 1]) return std::unexpected("Resolucion temporal insuficiente");
        grid[i] = t;
    }
    return grid;
}

namespace {

bool finiteVector(const std::vector<double>& values) {
    return std::all_of(values.begin(), values.end(), isFiniteVal);
}

// El estado de entrada no se modifica: un intento rechazado no adelanta el reloj.
template<class Derivative>
std::vector<double> rk4Step(const std::vector<double>& state, double start, double end,
                            const Derivative& derivative) {
    const double h = end - start;
    const double mid = std::midpoint(start, end);
    std::vector<double> tmp(state.size());
    const auto k1 = derivative(start, state);
    for (std::size_t i = 0; i < state.size(); ++i) tmp[i] = state[i] + 0.5 * h * k1[i];
    const auto k2 = derivative(mid, tmp);
    for (std::size_t i = 0; i < state.size(); ++i) tmp[i] = state[i] + 0.5 * h * k2[i];
    const auto k3 = derivative(mid, tmp);
    for (std::size_t i = 0; i < state.size(); ++i) tmp[i] = state[i] + h * k3[i];
    const auto k4 = derivative(end, tmp);
    for (std::size_t i = 0; i < state.size(); ++i) {
        tmp[i] = state[i] + (h / 6.0) * (k1[i] + 2.0 * k2[i] + 2.0 * k3[i] + k4[i]);
    }
    return tmp;
}

} // namespace

TimeResponse simulateStateSpaceRK4(const StateSpace& ss,
                                   double tEnd,
                                   double dt,
                                   const std::function<std::vector<double>(double)>& inputFn,
                                   const std::vector<double>& x0) {
    return simulateStateSpaceRK4Configured(ss, tEnd, dt, inputFn, x0, {});
}

TimeResponse simulateStateSpaceRK4Configured(
    const StateSpace& ss, double tEnd, double dt,
    const std::function<std::vector<double>(double)>& inputFn,
    const std::vector<double>& x0, const Rk4Options& options) {
    TimeResponse res;
    res.info.stable = false;
    if (!ss.isValid() || !isFiniteVal(dt) || dt <= 0.0) {
        res.error = "Espacio de estados o dt invalido";
        return res;
    }
    const bool discrete = ss.ts != 0.0;
    const double period = discrete ? (ss.ts > 0.0 ? ss.ts : 1.0) : dt;
    const auto grid = responseTimes(tEnd, period, discrete ? 19999 : 25000, discrete);
    if (!grid) {
        res.error = grid.error();
        return res;
    }
    if (!discrete && (options.maxAttempts < 1 || options.maxAttempts > 5000000 ||
        (options.adaptive && (!isFiniteVal(options.absTol) || !isFiniteVal(options.relTol) ||
                             options.absTol <= 0.0 || options.relTol < 0.0)))) {
        res.error = "Tolerancias o presupuesto de RK4 invalidos";
        return res;
    }

    const int n = ss.stateDim();
    const int m = ss.inputDim();
    if ((!x0.empty() && x0.size() != static_cast<std::size_t>(n)) || !finiteVector(x0)) {
        res.error = "Estado inicial de dimension incorrecta o no finito";
        return res;
    }
    std::vector<double> x = x0.empty() ? std::vector<double>(static_cast<std::size_t>(n), 0.0) : x0;
    res.t.reserve(grid->size());
    res.y.reserve(grid->size());
    res.u.reserve(grid->size());
    res.states.reserve(grid->size());

    auto input = [&](double t) {
        auto u = inputFn ? inputFn(t) : std::vector<double>(static_cast<std::size_t>(m), 1.0);
        if (u.size() != static_cast<std::size_t>(m) || !finiteVector(u)) {
            res.error = "Entrada de dimension incorrecta o no finita";
            u.assign(static_cast<std::size_t>(m), 0.0);
        }
        return u;
    };
    auto dynamics = [&](const std::vector<double>& xv, const std::vector<double>& u) {
        std::vector<double> dx(static_cast<std::size_t>(n), 0.0);
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) dx[i] += ss.A.at(i, j) * xv[j];
            for (int j = 0; j < m; ++j) dx[i] += ss.B.at(i, j) * u[j];
        }
        return dx;
    };
    auto deriv = [&](double t, const std::vector<double>& xv) {
        return dynamics(xv, input(t));
    };

    double nextH = dt;
    for (std::size_t k = 0; k < grid->size(); ++k) {
        const double tk = (*grid)[k];
        const auto u = input(tk);
        if (!res.error.empty()) return res;
        double y = 0.0;
        for (int j = 0; j < n; ++j) y += ss.C.at(0, j) * x[j];
        for (int j = 0; j < m; ++j) y += ss.D.at(0, j) * u[j];
        if (!isFiniteVal(y) || std::abs(y) > 1e12 || !finiteVector(x)) {
            res.error = "Divergencia numerica en el espacio de estados";
            return res;
        }
        res.t.push_back(tk);
        res.y.push_back(y);
        res.u.push_back(u[0]);
        res.states.push_back(x);
        if (k + 1 == grid->size()) break;
        if (discrete) {
            x = dynamics(x, u);
            ++res.acceptedSteps;
            continue;
        }
        if (n == 0) continue; // y = D u; no hay estado que integrar.

        const double target = (*grid)[k + 1];
        for (double t = tk; t < target;) {
            if (res.acceptedSteps + res.rejectedSteps >= options.maxAttempts) {
                res.error = "Presupuesto de pasos RK4 agotado antes de tEnd";
                return res;
            }
            const double slack = 8.0 * std::numeric_limits<double>::epsilon() * target;
            const double end = !options.adaptive || nextH >= (target - t) - slack ? target : std::min(target, t + nextH);
            const double mid = std::midpoint(t, end);
            if (!(t < mid && mid < end)) {
                res.error = "Resolucion temporal insuficiente para RK4";
                return res;
            }
            auto trial = rk4Step(x, t, end, deriv);
            if (!res.error.empty()) return res;
            if (options.adaptive) {
                // Error del esquema fino (dos medios pasos, orden cuatro).
                const auto half = rk4Step(x, t, mid, deriv);
                auto fine = rk4Step(half, mid, end, deriv);
                if (!res.error.empty()) return res;
                double err = 0.0;
                for (std::size_t i = 0; i < x.size(); ++i) {
                    const double scale = options.absTol + options.relTol * std::max(std::abs(x[i]), std::abs(fine[i]));
                    const double ratio = (std::abs(fine[i] - trial[i]) / 15.0) / scale;
                    if (!isFiniteVal(ratio) || !isFiniteVal(scale)) {
                        err = std::numeric_limits<double>::infinity();
                        break;
                    }
                    err = std::max(err, ratio);
                }
                const double factor = err == 0.0 ? 4.0 : std::clamp(0.9 * std::pow(err, -0.2), 0.1, 4.0);
                nextH = std::min(dt, (end - t) * factor);
                if (err > 1.0) {
                    ++res.rejectedSteps;
                    continue;
                }
                trial = std::move(fine);
            }
            if (!finiteVector(trial)) {
                res.error = "Estado RK4 no finito";
                return res;
            }
            x = std::move(trial);
            t = end;
            ++res.acceptedSteps;
        }
    }
    res.ok = true;
    res.info = computeStepInfo(res.t, res.y, res.u.back());
    return res;
}

static double autoSelectHorizon(const TransferFunction& g) {
    const auto pz = computePolesZeros(g);
    if (g.isDiscrete()) {
        const double Ts = g.ts > 0.0 ? g.ts : 1.0;
        return 30.0 * Ts;
    }
    double slowestNegRe = 1e9;
    for (const auto& p : pz.poles) {
        if (p.real() < -1e-4) slowestNegRe = std::min(slowestNegRe, -p.real());
    }
    if (slowestNegRe < 1e8) {
        return std::clamp(7.0 / slowestNegRe, 1.0, 60.0);
    }
    return 10.0;
}

TimeResponse simulateStep(const TransferFunction& g, double tEnd, int numPoints) {
    TimeResponse res;
    const auto ssExp = tfToStateSpace(g);
    if (!ssExp) {
        res.error = ssExp.error();
        return res;
    }
    const double horizon = (tEnd > 0.0) ? tEnd : autoSelectHorizon(g);
    const int pts = std::clamp(numPoints, 20, 10000);
    const double dt = horizon / static_cast<double>(pts);
    return simulateStateSpaceRK4(*ssExp, horizon, dt, [](double) { return std::vector<double>{1.0}; });
}

TimeResponse simulateImpulse(const TransferFunction& g, double tEnd, int numPoints) {
    TimeResponse res;
    const auto ssExp = tfToStateSpace(g);
    if (!ssExp) {
        res.error = ssExp.error();
        return res;
    }
    const auto& ss = *ssExp;
    const double horizon = (tEnd > 0.0) ? tEnd : autoSelectHorizon(g);
    const int pts = std::clamp(numPoints, 20, 10000);
    const double dt = horizon / static_cast<double>(pts);
    if (ss.ts != 0.0) {
        const double Ts = ss.ts > 0.0 ? ss.ts : 1.0;
        return simulateStateSpaceRK4(ss, horizon, dt, [Ts](double t) {
            return std::vector<double>{t < 0.5 * Ts ? (1.0 / Ts) : 0.0};
        });
    }
    // En continuo, respuesta al impulso de (A,B,C,0): x(0+) = B, u(t) = 0
    std::vector<double> x0(static_cast<std::size_t>(ss.stateDim()), 0.0);
    for (int i = 0; i < ss.stateDim(); ++i) x0[static_cast<std::size_t>(i)] = ss.B.at(i, 0);
    return simulateStateSpaceRK4(ss, horizon, dt, [](double) { return std::vector<double>{0.0}; }, x0);
}

TimeResponse simulateClosedLoopPid(const TransferFunction& plant,
                                   const PidParams& pid,
                                   double tEnd,
                                   double dt) {
    TimeResponse res;
    res.info.stable = false;
    const auto ssExp = tfToStateSpace(plant);
    if (!ssExp) {
        res.error = ssExp.error();
        return res;
    }
    if (plant.isDiscrete()) {
        res.error = "simulateClosedLoopPid requiere planta continua G(s)";
        return res;
    }
    const auto grid = responseTimes(tEnd, dt, 25000);
    if (!grid) {
        res.error = grid.error();
        return res;
    }
    if (!isFiniteVal(pid.kp) || !isFiniteVal(pid.ki) || !isFiniteVal(pid.kd) ||
        !isFiniteVal(pid.filterOmega) || pid.filterOmega <= 0.0 || !isFiniteVal(pid.setpoint) ||
        !isFiniteVal(pid.uMin) || !isFiniteVal(pid.uMax) || pid.uMin > pid.uMax) {
        res.error = "Ganancias, frecuencia del filtro o limites de PID invalidos";
        return res;
    }

    const auto& ss = *ssExp;
    const int n = ss.stateDim();
    const double N = pid.filterOmega;
    const double normScale = std::max(n > 0 ? ss.A.normInf() : 0.0, N);

    // Estado aumentado: [x_plant (n), x_int, x_deriv_filt]
    std::vector<double> state(static_cast<std::size_t>(n + 2), 0.0);
    const double d0 = ss.D.at(0, 0);
    const double kEff = pid.kp + pid.kd * N;
    const double denom = 1.0 + kEff * d0;
    if (!isFiniteVal(denom) || denom <= 1e-12) {
        res.error = "Lazo algebraico PID singular o sin solucion saturada univoca";
        return res;
    }

    auto evalControl = [&](const std::vector<double>& st, double& yOut, double& uOut, bool& satOut) {
        double cx = 0.0;
        for (int j = 0; j < n; ++j) cx += ss.C.at(0, j) * st[static_cast<std::size_t>(j)];
        const double xInt = st[static_cast<std::size_t>(n)];
        const double xDf = st[static_cast<std::size_t>(n + 1)];
        // Resolver lazo algebraico exacto cuando D != 0:
        // y = cx + d0*u, e = r - y, u_raw = kp*e + ki*xInt + kd*N*(e - xDf)
        // => u_raw = ((kp + kd*N)*(r - cx) + ki*xInt - kd*N*xDf) / (1 + (kp + kd*N)*d0)
        const double uRaw = (kEff * (pid.setpoint - cx) + pid.ki * xInt - pid.kd * N * xDf) / denom;
        uOut = std::clamp(uRaw, pid.uMin, pid.uMax);
        satOut = (uOut != uRaw);
        yOut = cx + d0 * uOut;
    };

    auto deriv = [&](double, const std::vector<double>& st) {
        double yk = 0.0, uk = 0.0;
        bool sat = false;
        evalControl(st, yk, uk, sat);
        const double err = pid.setpoint - yk;

        std::vector<double> d(static_cast<std::size_t>(n + 2), 0.0);
        for (int i = 0; i < n; ++i) {
            double s = ss.B.at(i, 0) * uk;
            for (int j = 0; j < n; ++j) s += ss.A.at(i, j) * st[static_cast<std::size_t>(j)];
            d[static_cast<std::size_t>(i)] = s;
        }
        // Integrador con anti-windup condicional (clamping)
        bool freezeInt = false;
        if (pid.antiWindup && sat) {
            const double drive = pid.ki * err;
            freezeInt = (uk >= pid.uMax && drive > 0.0) || (uk <= pid.uMin && drive < 0.0);
        }
        d[static_cast<std::size_t>(n)] = freezeInt ? 0.0 : err;
        // Filtro derivativo: d(xDf)/dt = N * (e - xDf)
        d[static_cast<std::size_t>(n + 1)] = N * (err - st[static_cast<std::size_t>(n + 1)]);
        return d;
    };

    res.t.reserve(grid->size());
    res.y.reserve(grid->size());
    res.u.reserve(grid->size());
    res.states.reserve(grid->size());
    for (std::size_t step = 0; step < grid->size(); ++step) {
        const double tk = (*grid)[step];
        double yk = 0.0, uk = 0.0;
        bool sat = false;
        evalControl(state, yk, uk, sat);
        if (!isFiniteVal(yk) || std::abs(yk) > 1e12 || !isFiniteVal(uk) || !finiteVector(state)) {
            res.error = "Divergencia numerica en PID";
            return res;
        }
        res.t.push_back(tk);
        res.y.push_back(yk);
        res.u.push_back(uk);
        res.states.push_back(state);
        if (step + 1 == grid->size()) break;

        const double span = (*grid)[step + 1] - tk;
        const double scaled = normScale * span;
        const int subSteps = scaled > 0.2 ? static_cast<int>(std::min(200.0, std::ceil(scaled / 0.15))) : 1;
        for (int sub = 0; sub < subSteps; ++sub) {
            state = rk4Step(state, 0.0, span / subSteps, deriv); // sistema autónomo
            ++res.acceptedSteps;
        }
    }

    res.ok = true;
    res.info = computeStepInfo(res.t, res.y, pid.setpoint);
    return res;
}

// ============================================================================
// Bode, Nyquist, Poles/Zeros, Root Locus
// ============================================================================

ControlBodeResult computeControlBode(const TransferFunction& g,
                                     double wMin,
                                     double wMax,
                                     int points) {
    ControlBodeResult out;
    if (!g.isValid()) {
        out.error = "Funcion de transferencia invalida para Bode";
        return out;
    }
    if (wMin <= 0.0 || wMax <= wMin || points < 2) {
        out.error = "Rango de frecuencias invalido para Bode";
        return out;
    }
    const double effWMax = (g.ts > 0.0) ? std::min(wMax, kPi / g.ts * 0.999) : wMax;
    const int pts = std::clamp(points, 8, 4000);
    out.freqRadS.reserve(static_cast<std::size_t>(pts));
    out.magDb.reserve(static_cast<std::size_t>(pts));
    out.phaseDeg.reserve(static_cast<std::size_t>(pts));

    const double logMin = std::log10(wMin);
    const double logMax = std::log10(std::max(wMin * 1.01, effWMax));
    double prevPhase = 0.0;
    bool hasPrev = false;

    for (int i = 0; i < pts; ++i) {
        const double frac = static_cast<double>(i) / static_cast<double>(pts - 1);
        const double w = std::pow(10.0, logMin + frac * (logMax - logMin));
        const std::complex<double> sOrZ = g.isDiscrete()
                                              ? std::exp(std::complex<double>{0.0, w * (g.ts > 0.0 ? g.ts : 1.0)})
                                              : std::complex<double>{0.0, w};
        const auto val = g.eval(sOrZ);
        const double mag = std::max(1e-18, std::abs(val));
        const double db = 20.0 * std::log10(mag);
        double ph = std::arg(val) * 180.0 / kPi;
        if (hasPrev) {
            while (ph - prevPhase > 180.0) ph -= 360.0;
            while (ph - prevPhase < -180.0) ph += 360.0;
        }
        prevPhase = ph;
        hasPrev = true;

        out.freqRadS.push_back(w);
        out.magDb.push_back(db);
        out.phaseDeg.push_back(ph);
    }

    // Cruce de ganancia (magDb = 0 dB -> Margen de fase PM = 180 + phase)
    for (int i = 1; i < pts; ++i) {
        const double m0 = out.magDb[static_cast<std::size_t>(i - 1)];
        const double m1 = out.magDb[static_cast<std::size_t>(i)];
        if ((m0 >= 0.0 && m1 <= 0.0) || (m0 <= 0.0 && m1 >= 0.0)) {
            const double frac = (std::abs(m1 - m0) > 1e-12) ? (-m0 / (m1 - m0)) : 0.5;
            const double wgc = std::pow(10.0, std::log10(out.freqRadS[static_cast<std::size_t>(i - 1)]) +
                                                  frac * (std::log10(out.freqRadS[static_cast<std::size_t>(i)]) -
                                                          std::log10(out.freqRadS[static_cast<std::size_t>(i - 1)])));
            const double phGc = out.phaseDeg[static_cast<std::size_t>(i - 1)] +
                                frac * (out.phaseDeg[static_cast<std::size_t>(i)] -
                                        out.phaseDeg[static_cast<std::size_t>(i - 1)]);
            double pm = 180.0 + phGc;
            while (pm > 360.0) pm -= 360.0;
            while (pm < -360.0) pm += 360.0;
            out.gainCrossoverRadS = wgc;
            out.phaseMarginDeg = pm;
            out.hasPhaseMargin = true;
            break;
        }
    }

    // Cruce de fase (phase = -180° mod 360° -> Margen de ganancia GM = -magDb)
    for (int i = 1; i < pts; ++i) {
        const double p0 = out.phaseDeg[static_cast<std::size_t>(i - 1)];
        const double p1 = out.phaseDeg[static_cast<std::size_t>(i)];
        // Buscar cruce por -180° (o -540°, +180°)
        for (double target : {-180.0, -540.0, 180.0}) {
            if ((p0 >= target && p1 <= target) || (p0 <= target && p1 >= target)) {
                const double frac = (std::abs(p1 - p0) > 1e-12) ? ((target - p0) / (p1 - p0)) : 0.5;
                const double wpc = std::pow(10.0, std::log10(out.freqRadS[static_cast<std::size_t>(i - 1)]) +
                                                      frac * (std::log10(out.freqRadS[static_cast<std::size_t>(i)]) -
                                                              std::log10(out.freqRadS[static_cast<std::size_t>(i - 1)])));
                const double magPc = out.magDb[static_cast<std::size_t>(i - 1)] +
                                     frac * (out.magDb[static_cast<std::size_t>(i)] -
                                             out.magDb[static_cast<std::size_t>(i - 1)]);
                out.phaseCrossoverRadS = wpc;
                out.gainMarginDb = -magPc;
                out.hasGainMargin = true;
                break;
            }
        }
        if (out.hasGainMargin) break;
    }

    out.ok = true;
    return out;
}

NyquistResult computeNyquist(const TransferFunction& g,
                             double wMin,
                             double wMax,
                             int points) {
    NyquistResult out;
    if (!g.isValid()) {
        out.error = "Funcion de transferencia invalida para Nyquist";
        return out;
    }
    if (wMin <= 0.0 || wMax <= wMin || points < 2) {
        out.error = "Rango de frecuencias invalido para Nyquist";
        return out;
    }
    const double effWMax = (g.ts > 0.0) ? std::min(wMax, kPi / g.ts * 0.999) : wMax;
    const int pts = std::clamp(points, 8, 4000);
    const double logMin = std::log10(wMin);
    const double logMax = std::log10(std::max(wMin * 1.01, effWMax));

    out.freqRadS.reserve(static_cast<std::size_t>(pts));
    out.real.reserve(static_cast<std::size_t>(pts));
    out.imag.reserve(static_cast<std::size_t>(pts));
    double minDist = std::numeric_limits<double>::infinity();

    for (int i = 0; i < pts; ++i) {
        const double frac = static_cast<double>(i) / static_cast<double>(pts - 1);
        const double w = std::pow(10.0, logMin + frac * (logMax - logMin));
        const std::complex<double> sOrZ = g.isDiscrete()
                                              ? std::exp(std::complex<double>{0.0, w * (g.ts > 0.0 ? g.ts : 1.0)})
                                              : std::complex<double>{0.0, w};
        const auto val = g.eval(sOrZ);
        if (!isFiniteVal(val.real()) || !isFiniteVal(val.imag())) continue;
        out.freqRadS.push_back(w);
        out.real.push_back(val.real());
        out.imag.push_back(val.imag());
        minDist = std::min(minDist, std::abs(val - std::complex<double>{-1.0, 0.0}));
    }
    out.minDistToNegOne = std::isfinite(minDist) ? minDist : 0.0;
    out.ok = !out.real.empty();
    return out;
}

PoleZeroMap computePolesZeros(const TransferFunction& g) {
    PoleZeroMap pz;
    if (!g.isValid()) {
        pz.error = "Funcion de transferencia invalida";
        return pz;
    }
    const auto gn = g.normalized();
    pz.discrete = gn.isDiscrete();
    pz.zeros = polyRoots(gn.num);
    pz.poles = polyRoots(gn.den);
    pz.stable = true;
    for (const auto& p : pz.poles) {
        if (pz.discrete) {
            if (std::abs(p) >= 1.0 - 1e-9) pz.stable = false;
        } else {
            if (p.real() >= -1e-9) pz.stable = false;
        }
    }
    pz.ok = true;
    return pz;
}

RootLocusResult computeRootLocus(const TransferFunction& g,
                                 const std::vector<double>& kValues) {
    RootLocusResult rl;
    if (!g.isValid()) {
        rl.error = "Funcion de transferencia invalida para rlocus";
        return rl;
    }
    const auto gn = g.normalized();
    const int nBranches = std::max(static_cast<int>(gn.den.size()), static_cast<int>(gn.num.size())) - 1;
    if (nBranches <= 0) {
        rl.error = "El sistema no tiene polos ni ceros para trazar rlocus";
        return rl;
    }

    rl.discrete = gn.isDiscrete();
    if (!kValues.empty()) {
        rl.gains = kValues;
    } else {
        rl.gains.push_back(0.0);
        for (int i = 0; i < 120; ++i) {
            const double frac = static_cast<double>(i) / 119.0;
            rl.gains.push_back(std::pow(10.0, -2.5 + frac * 5.5));
        }
    }

    rl.branches.assign(static_cast<std::size_t>(nBranches), {});
    std::vector<std::complex<double>> prevRoots;

    for (double K : rl.gains) {
        const auto charPoly = polyAdd(gn.den, polyScale(gn.num, K));
        auto roots = polyRoots(charPoly);
        while (static_cast<int>(roots.size()) < nBranches) roots.emplace_back(0.0, 0.0);

        if (prevRoots.empty()) {
            std::sort(roots.begin(), roots.end(), [](const auto& a, const auto& b) {
                if (std::abs(a.real() - b.real()) > 1e-9) return a.real() < b.real();
                return a.imag() < b.imag();
            });
            prevRoots = roots;
        } else {
            // Emparejar raíces nuevas con ramas previas por mínima distancia (greedy óptimo para pasos suaves)
            std::vector<bool> used(roots.size(), false);
            std::vector<std::complex<double>> ordered(static_cast<std::size_t>(nBranches));
            for (int b = 0; b < nBranches; ++b) {
                int bestIdx = -1;
                double bestDist = std::numeric_limits<double>::infinity();
                for (std::size_t j = 0; j < roots.size(); ++j) {
                    if (used[j]) continue;
                    const double d = std::abs(roots[j] - prevRoots[static_cast<std::size_t>(b)]);
                    if (d < bestDist) {
                        bestDist = d;
                        bestIdx = static_cast<int>(j);
                    }
                }
                if (bestIdx >= 0) {
                    used[static_cast<std::size_t>(bestIdx)] = true;
                    ordered[static_cast<std::size_t>(b)] = roots[static_cast<std::size_t>(bestIdx)];
                }
            }
            prevRoots = std::move(ordered);
        }

        for (int b = 0; b < nBranches; ++b) {
            rl.branches[static_cast<std::size_t>(b)].push_back(prevRoots[static_cast<std::size_t>(b)]);
        }
    }

    rl.ok = true;
    return rl;
}

// ============================================================================
// Plantas Curriculares TEC (05 Control / EL-5409)
// ============================================================================

CurricularPlant plantMassSpringDamper(double m, double b, double k) {
    CurricularPlant p;
    p.id = "mass_spring_damper";
    p.name = "Sistema Masa-Resorte-Amortiguador";
    p.courseCode = "EL-4514";
    p.description = "Planta mecanica de segundo orden G(s) = 1 / (m*s^2 + b*s + k).";
    p.tf = TransferFunction{{1.0}, {m, b, k}, 0.0}.normalized();
    p.ss = *tfToStateSpace(p.tf);
    p.suggestedPid = {12.0, 8.0, 2.5, 80.0, -50.0, 50.0, true, 1.0};
    p.suggestedTEnd = 10.0;
    return p;
}

CurricularPlant plantDcMotor(double J, double b, double K, double R, double L) {
    CurricularPlant p;
    p.id = "dc_motor";
    p.name = "Motor DC (Velocidad Angular)";
    p.courseCode = "EL-4514";
    p.description = "Motor DC electromecanico G(s) = K / ((J*s + b)*(L*s + R) + K^2).";
    p.tf = TransferFunction{{K}, {J * L, J * R + b * L, b * R + K * K}, 0.0}.normalized();
    p.ss = *tfToStateSpace(p.tf);
    p.suggestedPid = {100.0, 200.0, 10.0, 100.0, -24.0, 24.0, true, 1.0};
    p.suggestedTEnd = 3.0;
    return p;
}

CurricularPlant plantInvertedPendulum(double M, double m, double b, double I, double l) {
    CurricularPlant p;
    p.id = "inverted_pendulum";
    p.name = "Pendulo Invertido Linealizado";
    p.courseCode = "EL-4514";
    p.description = "Modelo linealizado alrededor de theta=0 (planta inestable de lazo abierto).";
    constexpr double g = 9.81;
    const double q = (M + m) * (I + m * l * l) - (m * l) * (m * l);
    // G_theta(s) = (m*l/q)*s / (s^3 + (b*(I+m*l^2)/q)*s^2 - ((M+m)*m*g*l/q)*s - b*m*g*l/q)
    p.tf = TransferFunction{
        {m * l / q, 0.0},
        {1.0, b * (I + m * l * l) / q, -(M + m) * m * g * l / q, -b * m * g * l / q},
        0.0
    }.normalized();
    p.ss = *tfToStateSpace(p.tf);
    p.suggestedPid = {100.0, 1.0, 20.0, 120.0, -40.0, 40.0, true, 0.0};
    p.suggestedTEnd = 5.0;
    return p;
}

CurricularPlant plantTrms33942() {
    CurricularPlant p;
    p.id = "trms_33942";
    p.name = "TRMS 33-942 (Canal de Cabeceo - EL-5409)";
    p.courseCode = "EL-5409";
    p.description = "Modelo linealizado del rotor principal del Twin Rotor MIMO System Feedback 33-942 "
                    "(subamortiguado con actuador de primer orden).";
    // Dinámica típica de cabeceo (pitch): G(s) = 1.359 / ((0.75*s + 1)*(s^2 + 0.42*s + 4.84))
    const auto d = polyMul({0.75, 1.0}, {1.0, 0.42, 4.84});
    p.tf = TransferFunction{{1.359}, d, 0.0}.normalized();
    p.ss = *tfToStateSpace(p.tf);
    p.suggestedPid = {1.8, 1.2, 2.0, 60.0, -2.5, 2.5, true, 0.5};
    p.suggestedTEnd = 12.0;
    return p;
}

std::vector<CurricularPlant> listCurricularPlants() {
    return {
        plantMassSpringDamper(),
        plantDcMotor(),
        plantInvertedPendulum(),
        plantTrms33942()
    };
}

std::expected<CurricularPlant, std::string> findCurricularPlant(const std::string& id) {
    for (const auto& p : listCurricularPlants()) {
        if (p.id == id) return p;
    }
    return std::unexpected("Planta curricular no encontrada: " + id);
}

// ============================================================================
// Serialización JSON
// ============================================================================

std::string stepInfoToJson(const StepInfo& info) {
    std::ostringstream oss;
    oss << "{\"riseTime\":" << fmtNum(info.riseTime)
        << ",\"settlingTime\":" << fmtNum(info.settlingTime)
        << ",\"settlingMin\":" << fmtNum(info.settlingMin)
        << ",\"settlingMax\":" << fmtNum(info.settlingMax)
        << ",\"overshootPct\":" << fmtNum(info.overshootPct)
        << ",\"undershootPct\":" << fmtNum(info.undershootPct)
        << ",\"peak\":" << fmtNum(info.peak)
        << ",\"peakTime\":" << fmtNum(info.peakTime)
        << ",\"steadyState\":" << fmtNum(info.steadyState)
        << ",\"steadyStateError\":" << fmtNum(info.steadyStateError)
        << ",\"stable\":" << (info.stable ? "true" : "false") << '}';
    return oss.str();
}

std::string timeResponseToJson(const TimeResponse& res) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (res.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(res.error) << "\""
        << ",\"acceptedSteps\":" << res.acceptedSteps
        << ",\"rejectedSteps\":" << res.rejectedSteps
        << ",\"t\":" << vecToJson(res.t)
        << ",\"y\":" << vecToJson(res.y)
        << ",\"u\":" << vecToJson(res.u)
        << ",\"stepInfo\":" << stepInfoToJson(res.info) << '}';
    return oss.str();
}

std::string controlBodeToJson(const ControlBodeResult& res) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (res.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(res.error) << "\""
        << ",\"freqRadS\":" << vecToJson(res.freqRadS)
        << ",\"magDb\":" << vecToJson(res.magDb)
        << ",\"phaseDeg\":" << vecToJson(res.phaseDeg)
        << ",\"hasGainMargin\":" << (res.hasGainMargin ? "true" : "false")
        << ",\"gainMarginDb\":" << fmtNum(res.gainMarginDb)
        << ",\"phaseCrossoverRadS\":" << fmtNum(res.phaseCrossoverRadS)
        << ",\"hasPhaseMargin\":" << (res.hasPhaseMargin ? "true" : "false")
        << ",\"phaseMarginDeg\":" << fmtNum(res.phaseMarginDeg)
        << ",\"gainCrossoverRadS\":" << fmtNum(res.gainCrossoverRadS) << '}';
    return oss.str();
}

std::string nyquistToJson(const NyquistResult& res) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (res.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(res.error) << "\""
        << ",\"freqRadS\":" << vecToJson(res.freqRadS)
        << ",\"real\":" << vecToJson(res.real)
        << ",\"imag\":" << vecToJson(res.imag)
        << ",\"minDistToNegOne\":" << fmtNum(res.minDistToNegOne) << '}';
    return oss.str();
}

std::string poleZeroToJson(const PoleZeroMap& pz) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (pz.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(pz.error) << "\""
        << ",\"discrete\":" << (pz.discrete ? "true" : "false")
        << ",\"stable\":" << (pz.stable ? "true" : "false")
        << ",\"poles\":" << complexVecToJson(pz.poles)
        << ",\"zeros\":" << complexVecToJson(pz.zeros) << '}';
    return oss.str();
}

std::string rootLocusToJson(const RootLocusResult& rl) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (rl.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(rl.error) << "\""
        << ",\"discrete\":" << (rl.discrete ? "true" : "false")
        << ",\"gains\":" << vecToJson(rl.gains)
        << ",\"branches\":[";
    for (std::size_t i = 0; i < rl.branches.size(); ++i) {
        if (i > 0) oss << ',';
        oss << complexVecToJson(rl.branches[i]);
    }
    oss << "]}";
    return oss.str();
}

std::string curricularPlantsToJson() {
    const auto plants = listCurricularPlants();
    std::ostringstream oss;
    oss << '[';
    for (std::size_t i = 0; i < plants.size(); ++i) {
        if (i > 0) oss << ',';
        const auto& p = plants[i];
        oss << "{\"id\":\"" << jsonEscape(p.id) << "\""
            << ",\"name\":\"" << jsonEscape(p.name) << "\""
            << ",\"courseCode\":\"" << jsonEscape(p.courseCode) << "\""
            << ",\"description\":\"" << jsonEscape(p.description) << "\""
            << ",\"tf\":\"" << jsonEscape(p.tf.toString()) << "\""
            << ",\"num\":" << vecToJson(p.tf.num)
            << ",\"den\":" << vecToJson(p.tf.den)
            << ",\"suggestedPid\":{\"kp\":" << fmtNum(p.suggestedPid.kp)
            << ",\"ki\":" << fmtNum(p.suggestedPid.ki)
            << ",\"kd\":" << fmtNum(p.suggestedPid.kd)
            << ",\"setpoint\":" << fmtNum(p.suggestedPid.setpoint) << "}"
            << ",\"suggestedTEnd\":" << fmtNum(p.suggestedTEnd) << '}';
    }
    oss << ']';
    return oss.str();
}

} // namespace lab::control
