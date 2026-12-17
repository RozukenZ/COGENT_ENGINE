#include "Localization.hpp"
#include "Logger.hpp"

#include <cctype>
#include <fstream>
#include <limits>
#include <sstream>

namespace Cogent::Core {

namespace {

// Signed distance & orthogonality tie-breaker from point P to directed segment A->B (CCW polygon -> inward normal = (-ty, tx))
struct EdgeDistanceSample {
    float absDist      = 1e9f;
    float signedDist   = -1e9f; // True Euclidean signed distance
    float pseudoDist   = -1e9f; // Signed perpendicular distance to infinite supporting line of edge
    float orthogonality = 0.0f; // |cross(dirToNearest, edgeTangent)| for Chlumsky corner tie-break
};

EdgeDistanceSample EvaluateSegmentDistance(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b) {
    EdgeDistanceSample out{};
    const glm::vec2 ab = b - a;
    const float lenSq = glm::dot(ab, ab);
    if (lenSq < 1e-12f) return out;

    const float len = std::sqrt(lenSq);
    const glm::vec2 t = ab / len;              // Unit edge tangent
    const glm::vec2 nIn(-t.y, t.x);            // Inward normal for CCW polygon
    const glm::vec2 ap = p - a;

    // Signed perpendicular distance to the infinite supporting line (exact linear plane!)
    out.pseudoDist = glm::dot(ap, nIn);

    const float proj = glm::dot(ap, ab) / lenSq;
    const float u    = std::clamp(proj, 0.0f, 1.0f);
    const glm::vec2 nearest = a + ab * u;
    const glm::vec2 diff = p - nearest;
    const float d = glm::length(diff);
    out.absDist = d;

    // Sign from cross product / pseudoDist
    const float sign = (out.pseudoDist >= 0.0f) ? 1.0f : -1.0f;
    out.signedDist = sign * d;

    if (d > 1e-7f) {
        const glm::vec2 dir = diff / d;
        out.orthogonality = std::abs(dir.x * t.y - dir.y * t.x);
    } else {
        out.orthogonality = 1.0f;
    }
    return out;
}

bool IsBetterEdge(const EdgeDistanceSample& cand, const EdgeDistanceSample& best) {
    const float diff = std::abs(cand.absDist - best.absDist);
    if (diff > 1e-5f) return cand.absDist < best.absDist;
    // Exact Chlumsky tie-breaker at shared vertices: prefer edge more orthogonal to (p - vertex)
    return cand.orthogonality > best.orthogonality;
}

// Point-in-polygon (ray casting) to ensure robust interior sign for arbitrary concave/convex polygons
bool PointInPolygonCCW(const glm::vec2& p, const std::vector<glm::vec2>& poly) {
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const glm::vec2& vi = poly[i];
        const glm::vec2& vj = poly[j];
        const bool intersect = ((vi.y > p.y) != (vj.y > p.y)) &&
            (p.x < (vj.x - vi.x) * (p.y - vi.y) / ((vj.y - vi.y) + 1e-12f) + vi.x);
        if (intersect) inside = !inside;
    }
    return inside;
}

std::string TrimWhitespace(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::vector<std::string> ParseCSVLine(const std::string& line) {
    std::vector<std::string> cols;
    std::string cur;
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                cur.push_back(c);
            }
        } else {
            if (c == '"') {
                inQuotes = true;
            } else if (c == ',') {
                cols.push_back(cur);
                cur.clear();
            } else if (c != '\r') {
                cur.push_back(c);
            }
        }
    }
    cols.push_back(cur);
    return cols;
}

bool ParseJSONString(const std::string& s, size_t& pos, std::string& out) {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == '"') return true;
        if (c == '\\' && pos < s.size()) {
            char esc = s[pos++];
            switch (esc) {
                case 'n':  out.push_back('\n'); break;
                case 't':  out.push_back('\t'); break;
                case 'r':  out.push_back('\r'); break;
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                default:   out.push_back(esc);  break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

} // namespace

// ============================================================================
// MSDFGenerator Implementation (Viktor Chlumsky 2015)
// ============================================================================

MSDFBitmap MSDFGenerator::GeneratePolygonMSDF(
    const std::vector<glm::vec2>& ccwPolygon,
    int width,
    int height,
    float pxRange)
{
    MSDFBitmap bmp{};
    if (ccwPolygon.size() < 3 || width <= 0 || height <= 0) return bmp;

    bmp.width   = width;
    bmp.height  = height;
    bmp.pxRange = std::max(1.0f, pxRange);
    bmp.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), glm::vec3(0.0f));

    const size_t n = ccwPolygon.size();

    // Chlumsky Cyclic Edge Coloring:
    //   0 = Yellow  (R+G = 0b011)
    //   1 = Cyan    (G+B = 0b110)
    //   2 = Magenta (R+B = 0b101)
    // Every adjacent edge pair shares exactly 1 channel and has 1 exclusive channel each -> exact 90-deg corners!
    static constexpr uint8_t kPalette[3] = { 0x3u, 0x6u, 0x5u }; // bit0=R, bit1=G, bit2=B
    std::vector<uint8_t> edgeColors(n, 0x7u);
    for (size_t i = 0; i < n; ++i) {
        edgeColors[i] = kPalette[i % 3];
    }
    if (n >= 2 && edgeColors[n - 1] == edgeColors[0]) {
        // Pick the secondary color that differs from BOTH edge[n-2] and edge[0]
        for (uint8_t c : kPalette) {
            if (c != edgeColors[0] && c != edgeColors[n - 2]) {
                edgeColors[n - 1] = c;
                break;
            }
        }
    }

    const float texelScale = 0.5f * (static_cast<float>(width) + static_cast<float>(height));
    const float invRange   = texelScale / bmp.pxRange;

    for (int y = 0; y < height; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
        for (int x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width);
            const glm::vec2 p(u, v);

            EdgeDistanceSample best[3];
            for (size_t i = 0; i < n; ++i) {
                const glm::vec2& a = ccwPolygon[i];
                const glm::vec2& b = ccwPolygon[(i + 1) % n];
                const EdgeDistanceSample s = EvaluateSegmentDistance(p, a, b);
                const uint8_t mask = edgeColors[i];
                for (int ch = 0; ch < 3; ++ch) {
                    if ((mask & (1u << ch)) != 0u) {
                        if (IsBetterEdge(s, best[ch])) {
                            best[ch] = s;
                        }
                    }
                }
            }

            // Use signed pseudo-distance per channel (preserves exact linear planes at sharp corners!)
            glm::vec3 rgb(
                std::clamp(0.5f + best[0].pseudoDist * invRange, 0.0f, 1.0f),
                std::clamp(0.5f + best[1].pseudoDist * invRange, 0.0f, 1.0f),
                std::clamp(0.5f + best[2].pseudoDist * invRange, 0.0f, 1.0f)
            );
            bmp.pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = rgb;
        }
    }
    return bmp;
}

SDFBitmap MSDFGenerator::GeneratePolygonSDF(
    const std::vector<glm::vec2>& ccwPolygon,
    int width,
    int height,
    float pxRange)
{
    SDFBitmap bmp{};
    if (ccwPolygon.size() < 3 || width <= 0 || height <= 0) return bmp;

    bmp.width   = width;
    bmp.height  = height;
    bmp.pxRange = std::max(1.0f, pxRange);
    bmp.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0.0f);

    const size_t n = ccwPolygon.size();
    const float texelScale = 0.5f * (static_cast<float>(width) + static_cast<float>(height));
    const float invRange   = texelScale / bmp.pxRange;

    for (int y = 0; y < height; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
        for (int x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width);
            const glm::vec2 p(u, v);

            float minDist = 1e9f;
            for (size_t i = 0; i < n; ++i) {
                const EdgeDistanceSample s = EvaluateSegmentDistance(p, ccwPolygon[i], ccwPolygon[(i + 1) % n]);
                if (s.absDist < minDist) minDist = s.absDist;
            }
            const bool inside = PointInPolygonCCW(p, ccwPolygon);
            const float sd    = inside ? minDist : -minDist;
            bmp.pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] =
                std::clamp(0.5f + sd * invRange, 0.0f, 1.0f);
        }
    }
    return bmp;
}

glm::vec3 MSDFGenerator::SampleBilinearMSDF(const MSDFBitmap& bmp, float u, float v) {
    if (bmp.empty()) return glm::vec3(0.0f);
    const float fx = u * static_cast<float>(bmp.width)  - 0.5f;
    const float fy = v * static_cast<float>(bmp.height) - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const glm::vec3 c00 = bmp.getTexel(x0,     y0);
    const glm::vec3 c10 = bmp.getTexel(x0 + 1, y0);
    const glm::vec3 c01 = bmp.getTexel(x0,     y0 + 1);
    const glm::vec3 c11 = bmp.getTexel(x0 + 1, y0 + 1);

    const glm::vec3 cx0 = glm::mix(c00, c10, tx);
    const glm::vec3 cx1 = glm::mix(c01, c11, tx);
    return glm::mix(cx0, cx1, ty);
}

float MSDFGenerator::SampleBilinearSDF(const SDFBitmap& bmp, float u, float v) {
    if (bmp.empty()) return 0.0f;
    const float fx = u * static_cast<float>(bmp.width)  - 0.5f;
    const float fy = v * static_cast<float>(bmp.height) - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const float c00 = bmp.getTexel(x0,     y0);
    const float c10 = bmp.getTexel(x0 + 1, y0);
    const float c01 = bmp.getTexel(x0,     y0 + 1);
    const float c11 = bmp.getTexel(x0 + 1, y0 + 1);

    const float cx0 = c00 + (c10 - c00) * tx;
    const float cx1 = c01 + (c11 - c01) * tx;
    return cx0 + (cx1 - cx0) * ty;
}

// ============================================================================
// LocalizationManager Implementation (EN / ID / JA + CSV/JSON + Pluralization)
// ============================================================================

LocalizationManager::LocalizationManager() {
    loadBuiltinDefaults();
}

LocalizationManager& LocalizationManager::Global() {
    static LocalizationManager s_instance;
    return s_instance;
}

std::string LocalizationManager::normalizeLocale(const std::string& code) {
    std::string out = TrimWhitespace(code);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (out == "jp" || out == "jpn" || out == "ja-jp") return "ja";
    if (out == "id-id" || out == "ind")                return "id";
    if (out == "en-us" || out == "en-gb" || out == "eng") return "en";
    return out.empty() ? std::string("en") : out;
}

std::string LocalizationManager::replaceCountPlaceholders(const std::string& tmpl, int count) {
    const std::string num = std::to_string(count);
    std::string out = tmpl;
    for (const char* ph : { "{n}", "{count}", "%d" }) {
        const std::string needle(ph);
        size_t pos = 0;
        while ((pos = out.find(needle, pos)) != std::string::npos) {
            out.replace(pos, needle.size(), num);
            pos += num.size();
        }
    }
    return out;
}

void LocalizationManager::loadBuiltinDefaults() {
    // Universal UI & HUD default string table (English / Bahasa Indonesia / Japanese)
    const char* kBuiltinCSV =
        "key,en,id,ja\n"
        "ui.hud_title,HUD Title,Judul HUD,HUD Title (JP)\n"
        "ui.start_game,Start Game,Mulai Permainan,Start (JP)\n"
        "ui.continue,Continue,Lanjutkan,Continue (JP)\n"
        "ui.settings,Settings,Pengaturan,Settings (JP)\n"
        "ui.quit,Quit,Keluar,Quit (JP)\n"
        "ui.pause,Paused,Dijeda,Paused (JP)\n"
        "ui.resume,Resume,Lanjut,Resume (JP)\n"
        "ui.hp,HP,Darah,HP\n"
        "ui.mp,MP,Energi,MP\n"
        "ui.score,Score,Skor,Score (JP)\n"
        "ui.inventory,Inventory,Inventaris,Inventory (JP)\n"
        "ui.press_any_key,Press Any Key,Tekan Tombol Apa Saja,Press Any Key (JP)\n"
        "ui.items.one,{n} item,{n} barang,{n} item (JP)\n"
        "ui.items.other,{n} items,{n} barang,{n} items (JP)\n"
        "ui.coins.zero,No coins,Tidak ada koin,0 coins (JP)\n"
        "ui.coins.one,{n} coin,{n} koin,{n} coin (JP)\n"
        "ui.coins.other,{n} coins,{n} koin,{n} coins (JP)\n";
    loadCSV(kBuiltinCSV);
}

bool LocalizationManager::setLocale(const std::string& localeCode) {
    const std::string norm = normalizeLocale(localeCode);
    if (norm == m_activeLocale) return true;
    m_activeLocale = norm;
    ++m_version;
    return true;
}

void LocalizationManager::setFallbackLocale(const std::string& fallbackCode) {
    m_fallbackLocale = normalizeLocale(fallbackCode);
    ++m_version;
}

std::vector<std::string> LocalizationManager::getAvailableLocales() const {
    std::vector<std::string> out;
    out.reserve(m_tables.size());
    for (const auto& kv : m_tables) out.push_back(kv.first);
    std::sort(out.begin(), out.end());
    return out;
}

void LocalizationManager::setEntry(const std::string& localeCode, const std::string& key, const std::string& value) {
    if (key.empty()) return;
    m_tables[normalizeLocale(localeCode)][key] = value;
    ++m_version;
}

bool LocalizationManager::hasKey(const std::string& key, const std::string& localeCode) const {
    const std::string loc = localeCode.empty() ? m_activeLocale : normalizeLocale(localeCode);
    auto it = m_tables.find(loc);
    return (it != m_tables.end()) && (it->second.find(key) != it->second.end());
}

std::string LocalizationManager::getForLocale(const std::string& localeCode, const std::string& key) const {
    const std::string loc = normalizeLocale(localeCode);
    if (auto it = m_tables.find(loc); it != m_tables.end()) {
        if (auto kit = it->second.find(key); kit != it->second.end()) {
            return kit->second;
        }
    }
    if (loc != m_fallbackLocale) {
        if (auto fb = m_tables.find(m_fallbackLocale); fb != m_tables.end()) {
            if (auto kit = fb->second.find(key); kit != fb->second.end()) {
                return kit->second;
            }
        }
    }
    return key;
}

std::string LocalizationManager::get(const std::string& key) const {
    return getForLocale(m_activeLocale, key);
}

std::string LocalizationManager::formatPlural(const std::string& keyBase, int count) const {
    // CLDR plural rule resolution:
    //   1. Exact ".zero" override if count == 0 and present in active or fallback locale
    //   2. ".one" when abs(count) == 1 (English & languages with singular/plural distinction)
    //   3. ".other" default
    std::string chosenKey;
    if (count == 0 && (hasKey(keyBase + ".zero", m_activeLocale) || hasKey(keyBase + ".zero", m_fallbackLocale))) {
        chosenKey = keyBase + ".zero";
    } else if (std::abs(count) == 1 && (hasKey(keyBase + ".one", m_activeLocale) || hasKey(keyBase + ".one", m_fallbackLocale))) {
        chosenKey = keyBase + ".one";
    } else if (hasKey(keyBase + ".other", m_activeLocale) || hasKey(keyBase + ".other", m_fallbackLocale)) {
        chosenKey = keyBase + ".other";
    } else {
        chosenKey = keyBase;
    }

    const std::string tmpl = get(chosenKey);
    return replaceCountPlaceholders(tmpl, count);
}

std::string LocalizationManager::resolveWidgetText(const std::string& rawText) const {
    if (rawText.empty()) return rawText;

    // Fast path: "@loc:key" or "@loc:key|count"
    if (rawText.rfind("@loc:", 0) == 0) {
        const std::string body = rawText.substr(5);
        const size_t bar = body.find('|');
        if (bar != std::string::npos) {
            const std::string keyBase = TrimWhitespace(body.substr(0, bar));
            int count = 0;
            try { count = std::stoi(TrimWhitespace(body.substr(bar + 1))); } catch (...) { count = 0; }
            return formatPlural(keyBase, count);
        }
        return get(TrimWhitespace(body));
    }

    // Inline interpolation: "Prefix @{ui.key} Suffix"
    if (rawText.find("@{") == std::string::npos) {
        return rawText;
    }

    std::string out;
    out.reserve(rawText.size());
    size_t pos = 0;
    while (pos < rawText.size()) {
        const size_t open = rawText.find("@{", pos);
        if (open == std::string::npos) {
            out.append(rawText, pos, std::string::npos);
            break;
        }
        out.append(rawText, pos, open - pos);
        const size_t close = rawText.find('}', open + 2);
        if (close == std::string::npos) {
            out.append(rawText, open, std::string::npos);
            break;
        }
        const std::string token = rawText.substr(open + 2, close - (open + 2));
        out.append(resolveWidgetText("@loc:" + token));
        pos = close + 1;
    }
    return out;
}

bool LocalizationManager::loadCSV(const std::string& csvContent) {
    std::istringstream ss(csvContent);
    std::string headerLine;
    while (std::getline(ss, headerLine)) {
        if (!TrimWhitespace(headerLine).empty()) break;
    }
    if (headerLine.empty()) return false;

    const auto headers = ParseCSVLine(headerLine);
    if (headers.size() < 2) return false;

    std::vector<std::string> locales;
    for (size_t i = 1; i < headers.size(); ++i) {
        locales.push_back(normalizeLocale(headers[i]));
    }

    size_t loadedRows = 0;
    std::string line;
    while (std::getline(ss, line)) {
        if (TrimWhitespace(line).empty()) continue;
        const auto cols = ParseCSVLine(line);
        if (cols.empty()) continue;
        const std::string key = TrimWhitespace(cols[0]);
        if (key.empty() || key[0] == '#') continue;

        for (size_t i = 1; i < cols.size() && (i - 1) < locales.size(); ++i) {
            if (!cols[i].empty()) {
                m_tables[locales[i - 1]][key] = cols[i];
            }
        }
        ++loadedRows;
    }

    if (loadedRows > 0) ++m_version;
    return loadedRows > 0;
}

bool LocalizationManager::loadJSON(const std::string& jsonContent) {
    // Lightweight nested JSON object parser: { "en": { "k": "v", ... }, "id": { ... } }
    size_t pos = 0;
    auto skipWs = [&]() {
        while (pos < jsonContent.size() && std::isspace(static_cast<unsigned char>(jsonContent[pos]))) ++pos;
    };

    skipWs();
    if (pos >= jsonContent.size() || jsonContent[pos] != '{') return false;
    ++pos;

    size_t entriesAdded = 0;
    while (pos < jsonContent.size()) {
        skipWs();
        if (pos >= jsonContent.size() || jsonContent[pos] == '}') break;
        if (jsonContent[pos] == ',') { ++pos; continue; }

        std::string localeKey;
        if (!ParseJSONString(jsonContent, pos, localeKey)) return false;
        skipWs();
        if (pos >= jsonContent.size() || jsonContent[pos] != ':') return false;
        ++pos;
        skipWs();
        if (pos >= jsonContent.size() || jsonContent[pos] != '{') return false;
        ++pos;

        const std::string normLocale = normalizeLocale(localeKey);
        while (pos < jsonContent.size()) {
            skipWs();
            if (pos >= jsonContent.size()) return false;
            if (jsonContent[pos] == '}') { ++pos; break; }
            if (jsonContent[pos] == ',') { ++pos; continue; }

            std::string entryKey, entryVal;
            if (!ParseJSONString(jsonContent, pos, entryKey)) return false;
            skipWs();
            if (pos >= jsonContent.size() || jsonContent[pos] != ':') return false;
            ++pos;
            if (!ParseJSONString(jsonContent, pos, entryVal)) return false;

            if (!entryKey.empty()) {
                m_tables[normLocale][entryKey] = entryVal;
                ++entriesAdded;
            }
        }
    }

    if (entriesAdded > 0) ++m_version;
    return entriesAdded > 0;
}

bool LocalizationManager::loadFromFile(const std::string& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        LOG_WARN("LocalizationManager: Failed to open string table: " + filePath);
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string content = buf.str();
    const std::string trimmed = TrimWhitespace(content);
    if (!trimmed.empty() && trimmed.front() == '{') {
        return loadJSON(content);
    }
    return loadCSV(content);
}

size_t LocalizationManager::getEntryCount(const std::string& localeCode) const {
    auto it = m_tables.find(normalizeLocale(localeCode));
    return (it != m_tables.end()) ? it->second.size() : 0u;
}

} // namespace Cogent::Core
