// A .clip file: "CSFCHUNK", then chunks. CHNKExta = one picture in 256 x 256 tiles packed with zlib (opacity, then colours),
// CHNKSQLi = an SQLite database that places the pictures in layers. Encrypted parts (3D) are not read.
#include "clipfile.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <set>
#include <sqlite3.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <zlib.h>

namespace {

constexpr int T = 256;

uint32_t be32(const uint8_t *p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint64_t be64(const uint8_t *p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
struct Span { const uint8_t *data = nullptr; size_t size = 0; };

// "BlockDataBeginChunk" and "Parameter" are stored as UTF-16, high byte first
bool is_text(const uint8_t *p, const uint8_t *end, const char *text)
{
    size_t n = strlen(text);
    if (p + 4 + 2 * n > end || be32(p) != n) return false;
    for (size_t i = 0; i < n; i++) if (p[4 + 2 * i] || p[5 + 2 * i] != text[i]) return false;
    return true;
}

struct Tiles {                                  // one picture
    int w = 0, h = 0, bx = 0, by = 0, channels = 0;     // channels: 5 = opacity + colour, 2 = opacity + grey, 1 = mask
    bool bits = false;                          // one bit per point and channel
    uint8_t rest = 0;                           // value of tiles that are not stored
    std::vector<Span> packed;                   // bx * by
    bool any = false, stored = false;           // some tile holds something; the file has the tiles at all
};

struct Layer {
    int64_t id = 0, next = 0, child = 0;
    int type = 0, folder = 0, mode = 0, opacity = 256, x = 0, y = 0, mask_x = 0, mask_y = 0;
    bool visible = false, clip = false, masked = false, colour = false, effect = false;
    uint8_t main[3] = {}, sub[3] = {};
    Tiles picture, mask;
};

inline uint8_t mul(int a, int b) { int t = a * b + 128; return uint8_t((t + (t >> 8)) >> 8); }
inline float lum(const float *c) { return .3f * c[0] + .59f * c[1] + .11f * c[2]; }
void set_lum(float *c, float l)
{
    float d = l - lum(c);
    for (int i = 0; i < 3; i++) c[i] += d;
    float n = std::min({c[0], c[1], c[2]}), x = std::max({c[0], c[1], c[2]});
    l = lum(c);
    if (n < 0) for (int i = 0; i < 3; i++) c[i] = l + (c[i] - l) * l / (l - n);
    if (x > 1) for (int i = 0; i < 3; i++) c[i] = l + (c[i] - l) * (1 - l) / (x - l);
}
float sat(const float *c) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }
void set_sat(float *c, float s)
{
    float n = std::min({c[0], c[1], c[2]}), x = std::max({c[0], c[1], c[2]});
    for (int i = 0; i < 3; i++) c[i] = x > n ? (c[i] - n) * s / (x - n) : 0;
}

enum { NORMAL, DARKEN, MULTIPLY, COLOR_BURN, LINEAR_BURN, SUBTRACT, DARKER, LIGHTEN, SCREEN, COLOR_DODGE, GLOW_DODGE, ADD, ADD_GLOW,
       LIGHTER, OVERLAY, SOFT_LIGHT, HARD_LIGHT, VIVID_LIGHT, LINEAR_LIGHT, PIN_LIGHT, HARD_MIX, DIFFERENCE, EXCLUSION, HUE,
       SATURATION, COLOR, BRIGHTNESS, THROUGH = 30, DIVIDE = 36 };
bool known(int mode) { return (mode >= 0 && mode <= BRIGHTNESS) || mode == THROUGH || mode == DIVIDE; }

float burn(float b, float s) { return b >= 1 ? 1 : s <= 0 ? 0 : 1 - std::min(1.f, (1 - b) / s); }
float dodge(float b, float s) { return b <= 0 ? 0 : s >= 1 ? 1 : std::min(1.f, b / (1 - s)); }

float mix(int mode, float b, float s)           // backdrop, source: one channel
{
    switch (mode) {
    case DARKEN: return std::min(b, s);
    case MULTIPLY: return b * s;
    case COLOR_BURN: return burn(b, s);
    case LINEAR_BURN: return std::max(0.f, b + s - 1);
    case SUBTRACT: return std::max(0.f, b - s);
    case LIGHTEN: return std::max(b, s);
    case SCREEN: return b + s - b * s;
    case COLOR_DODGE: case GLOW_DODGE: return dodge(b, s);
    case ADD: case ADD_GLOW: return std::min(1.f, b + s);
    case OVERLAY: return b <= .5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
    case HARD_LIGHT: return s <= .5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
    case SOFT_LIGHT: return s <= .5f ? b - (1 - 2 * s) * b * (1 - b) : b + (2 * s - 1) * (std::sqrt(b) - b);
    case VIVID_LIGHT: return s <= .5f ? burn(b, 2 * s) : dodge(b, 2 * s - 1);
    case LINEAR_LIGHT: return std::clamp(b + 2 * s - 1, 0.f, 1.f);
    case PIN_LIGHT: return s <= .5f ? std::min(b, 2 * s) : std::max(b, 2 * s - 1);
    case HARD_MIX: return b + s >= 1 ? 1 : 0;
    case DIFFERENCE: return std::fabs(b - s);
    case EXCLUSION: return b + s - 2 * b * s;
    case DIVIDE: return s <= 0 ? 1 : std::min(1.f, b / s);
    default: return s;
    }
}

void mix_colour(int mode, const float *b, const float *s, float *r)
{
    switch (mode) {
    case DARKER: memcpy(r, lum(s) < lum(b) ? s : b, 12); break;
    case LIGHTER: memcpy(r, lum(s) > lum(b) ? s : b, 12); break;
    case HUE: memcpy(r, s, 12); set_sat(r, sat(b)); set_lum(r, lum(b)); break;
    case SATURATION: memcpy(r, b, 12); set_sat(r, sat(s)); set_lum(r, lum(b)); break;
    case COLOR: memcpy(r, s, 12); set_lum(r, lum(b)); break;
    case BRIGHTNESS: memcpy(r, b, 12); set_lum(r, lum(s)); break;
    default: for (int i = 0; i < 3; i++) r[i] = mix(mode, b[i], s[i]);
    }
}

// puts src over dst; keep: dst keeps its opacity (a layer clipped to the one below)
void blend(uint8_t *dst, const uint8_t *src, int mode, int opacity, const uint8_t *mask, bool keep)
{
    for (int i = 0; i < T * T; i++, dst += 4, src += 4) {
        int a = src[3];
        if (!a) continue;
        if (mask) a = mul(a, mask[i]);
        if (opacity < 256) a = (a * opacity + 128) >> 8;
        if (!a || (keep && !dst[3])) continue;
        if (mode == NORMAL || !dst[3]) {
            if (a == 255 || !dst[3]) { memcpy(dst, src, 3); if (!keep) dst[3] = uint8_t(a); continue; }
            int base = keep ? 255 : dst[3], all = a * 255 + base * (255 - a);       // times 255
            for (int c = 0; c < 3; c++) dst[c] = uint8_t((src[c] * a * 255 + dst[c] * base * (255 - a) + all / 2) / all);
            if (!keep) dst[3] = uint8_t((all + 127) / 255);
            continue;
        }
        float b[3], s[3], r[3], sa = a / 255.f, da = keep ? 1 : dst[3] / 255.f, ra = sa + da - sa * da;
        for (int c = 0; c < 3; c++) b[c] = dst[c] / 255.f, s[c] = src[c] / 255.f;
        if (mode == ADD_GLOW || mode == GLOW_DODGE) {                               // opacity acts on the light, not on the result
            for (int c = 0; c < 3; c++) {
                float v = mode == ADD_GLOW ? std::min(1.f, b[c] + s[c] * sa) : dodge(b[c], s[c] * sa);
                r[c] = (da * v + (1 - da) * sa * s[c]) / ra;
            }
        } else {
            mix_colour(mode, b, s, r);
            for (int c = 0; c < 3; c++) r[c] = ((1 - sa) * da * b[c] + sa * (1 - da) * s[c] + sa * da * r[c]) / ra;
        }
        for (int c = 0; c < 3; c++) dst[c] = uint8_t(std::clamp(r[c], 0.f, 1.f) * 255 + .5f);
        if (!keep) dst[3] = uint8_t(ra * 255 + .5f);
    }
}

} // namespace

struct ClipFile::Private {
    const uint8_t *file = nullptr;
    size_t size = 0;
    bool mapped = false;
    sqlite3 *db = nullptr;
    std::map<std::string, Span> pictures;                   // of the CHNKExta chunks, by name
    std::map<int64_t, Layer> layers;
    int64_t root = 0;

    ~Private() { sqlite3_close(db); if (mapped) munmap(const_cast<uint8_t *>(file), size); }
    bool index();
    bool load(ClipFile &c);
    Tiles tiles(int64_t mipmap);
    bool unpack(const Tiles &t, int k, std::vector<uint8_t> &raw) const;
    bool region(const Tiles &t, int ox, int oy, uint8_t *out, const Layer &l) const;
    void region_mask(const Tiles &t, int ox, int oy, uint8_t *out) const;
    void group(int64_t first, int tx, int ty, uint8_t *dst) const;
    std::string unsupported(int64_t first) const;
    bool tree(int64_t first, int depth, std::set<int64_t> &seen) const;
};

struct Query {
    sqlite3_stmt *s = nullptr;
    Query(sqlite3 *db, const char *sql) { sqlite3_prepare_v2(db, sql, -1, &s, nullptr); }
    ~Query() { sqlite3_finalize(s); }
    bool row() { return s && sqlite3_step(s) == SQLITE_ROW; }
    int col(const char *name) { for (int i = 0; i < sqlite3_column_count(s); i++) if (!strcmp(sqlite3_column_name(s, i), name)) return i; return -1; }
    int64_t num(const char *name, int64_t none = 0) { int i = col(name); return i < 0 || sqlite3_column_type(s, i) == SQLITE_NULL ? none : sqlite3_column_int64(s, i); }
    Span blob(const char *name) { int i = col(name); if (i < 0) return {}; auto d = (const uint8_t *)sqlite3_column_blob(s, i); return {d, size_t(sqlite3_column_bytes(s, i))}; }
};

bool ClipFile::Private::index()
{
    if (size < 40 || memcmp(file, "CSFCHUNK", 8)) return false;
    Span sql;
    for (size_t at = 24; at + 16 <= size;) {
        uint64_t n = be64(file + at + 8);
        if (n > size - at - 16) break;
        const uint8_t *d = file + at + 16;
        if (!memcmp(file + at, "CHNKSQLi", 8)) sql = {d, size_t(n)};
        else if (!memcmp(file + at, "CHNKExta", 8) && n > 16) {
            uint64_t k = be64(d);
            if (k < n - 16) pictures[std::string((const char *)d + 8, k)] = {d + 16 + k, size_t(n - 16 - k)};
        }
        at += 16 + n;
    }
    if (!sql.data || sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK) return false;
    return sqlite3_deserialize(db, "main", const_cast<uint8_t *>(sql.data), sql.size, sql.size, SQLITE_DESERIALIZE_READONLY) == SQLITE_OK;
}

Tiles ClipFile::Private::tiles(int64_t mipmap)
{
    Tiles t;
    Query q(db, "select o.Attribute, o.BlockData from Mipmap m join MipmapInfo i on i.MainId = m.BaseMipmapInfo "
                "join Offscreen o on o.MainId = i.Offscreen where m.MainId = ?");
    if (!mipmap || !q.s) return t;
    sqlite3_bind_int64(q.s, 1, mipmap);
    if (!q.row()) return t;
    Span a = q.blob("Attribute"), name = q.blob("BlockData");
    const uint8_t *end = a.data + a.size;
    for (const uint8_t *p = a.data; p && p + 30 < end; p++) {
        if (!t.w && is_text(p, end, "Parameter") && p + 22 + 16 + 64 <= end) {
            t.w = be32(p + 22), t.h = be32(p + 26), t.bx = be32(p + 30), t.by = be32(p + 34);
        } else if (is_text(p, end, "InitColor") && p + 22 + 8 <= end) t.rest = be32(p + 26) ? 255 : 0;
    }
    if (t.w <= 0 || t.h <= 0 || t.bx <= 0 || t.by <= 0 || int64_t(t.bx) * t.by > 1 << 20) return Tiles();
    t.packed.resize(size_t(t.bx) * t.by);
    auto e = pictures.find(std::string((const char *)name.data, name.size));
    if (e == pictures.end()) return t;
    t.stored = true;
    const uint8_t *p = e->second.data;
    end = p + e->second.size;
    while (p + 4 < end && is_text(p + 4, end, "BlockDataBeginChunk")) {
        uint32_t length = be32(p);
        const uint8_t *j = p + 4 + 4 + 38;
        if (j + 20 > end || length > size_t(end - p) || length < 66) break;
        uint32_t k = be32(j), bytes = be32(j + 4);
        if (be32(j + 16) && k < t.packed.size() && j + 28 <= end) {
            uint32_t z = j[24] | j[25] << 8 | j[26] << 16 | uint32_t(j[27]) << 24;
            if (z <= size_t(end - j - 28)) t.packed[k] = {j + 28, z}, t.any = true;
        }
        t.bits = bytes < T * T;
        t.channels = t.bits ? bytes / (T * T / 8) : bytes / (T * T);
        if (t.channels < 1 || t.channels > 16) return Tiles();
        p += length;
    }
    return t;
}

bool ClipFile::Private::unpack(const Tiles &t, int k, std::vector<uint8_t> &raw) const
{
    size_t n = size_t(t.channels) * T * T / (t.bits ? 8 : 1);
    raw.resize(n);
    uLongf got = n;
    return uncompress(raw.data(), &got, t.packed[k].data, t.packed[k].size) == Z_OK && got == n;
}

// the part of a picture that lies on one tile of the canvas; false: nothing there
bool ClipFile::Private::region(const Tiles &t, int ox, int oy, uint8_t *out, const Layer &l) const
{
    bool any = false;
    static thread_local std::vector<uint8_t> raw;
    for (int by = std::max(0, oy >> 8); by <= std::min(t.by - 1, (oy + T - 1) >> 8); by++)
        for (int bx = std::max(0, ox >> 8); bx <= std::min(t.bx - 1, (ox + T - 1) >> 8); bx++) {
            int k = by * t.bx + bx;
            if (!t.packed[k].data || !unpack(t, k, raw)) continue;
            if (!any) memset(out, 0, T * T * 4), any = true;
            int x0 = std::max(ox, bx * T), x1 = std::min({ox + T, bx * T + T, t.w}), y0 = std::max(oy, by * T), y1 = std::min({oy + T, by * T + T, t.h});
            for (int y = y0; y < y1; y++) {
                uint8_t *o = out + ((y - oy) * T + x0 - ox) * 4;
                for (int x = x0; x < x1; x++, o += 4) {
                    int i = (y - by * T) * T + x - bx * T;
                    if (t.bits) {
                        auto bit = [&](int c) { return raw[c * T * T / 8 + i / 8] >> (7 - i % 8) & 1 ? 255 : 0; };
                        o[3] = bit(0);
                        o[0] = o[1] = o[2] = t.channels > 1 ? bit(1) : 0;
                    } else if (o[3] = raw[i]; t.channels >= 5) {
                        const uint8_t *c = &raw[T * T + i * 4];
                        o[0] = c[2], o[1] = c[1], o[2] = c[0];
                    } else o[0] = o[1] = o[2] = t.channels > 1 ? raw[T * T + i] : 0;
                    if (l.colour)                                   // layer colour: dark parts in one, light parts in the other
                        for (int c = 2, v = (o[0] * 77 + o[1] * 150 + o[2] * 29) >> 8; c >= 0; c--) o[c] = uint8_t((l.main[c] * (255 - v) + l.sub[c] * v + 127) / 255);
                }
            }
        }
    return any;
}

void ClipFile::Private::region_mask(const Tiles &t, int ox, int oy, uint8_t *out) const
{
    static thread_local std::vector<uint8_t> raw;
    memset(out, t.rest, T * T);
    for (int by = std::max(0, oy >> 8); by <= std::min(t.by - 1, (oy + T - 1) >> 8); by++)
        for (int bx = std::max(0, ox >> 8); bx <= std::min(t.bx - 1, (ox + T - 1) >> 8); bx++) {
            int k = by * t.bx + bx;
            if (!t.packed[k].data || !unpack(t, k, raw)) continue;
            int x0 = std::max(ox, bx * T), x1 = std::min({ox + T, bx * T + T, t.w}), y0 = std::max(oy, by * T), y1 = std::min({oy + T, by * T + T, t.h});
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    int i = (y - by * T) * T + x - bx * T;
                    out[(y - oy) * T + x - ox] = t.bits ? (raw[i / 8] >> (7 - i % 8) & 1 ? 255 : 0) : raw[i];
                }
        }
}

// all layers from `first` upwards onto dst (one tile)
void ClipFile::Private::group(int64_t first, int tx, int ty, uint8_t *dst) const
{
    std::vector<uint8_t> own, below, mask;
    const Layer *base = nullptr;                // the layer that clipped ones above it belong to, its picture is in `below`
    bool base_any = false;
    auto finish = [&] {
        if (base && base_any) blend(dst, below.data(), base->mode == THROUGH ? int(NORMAL) : base->mode, base->opacity, nullptr, false);
        base = nullptr;
    };
    for (int64_t id = first; id;) {
        auto it = layers.find(id);
        if (it == layers.end()) break;
        const Layer &l = it->second;
        id = l.next;
        auto above = layers.find(id);
        bool holds = !l.clip && above != layers.end() && above->second.clip;         // others are clipped to this one
        if (!l.clip) finish();
        if (holds) base = &l, base_any = false;
        if (!l.visible || (l.clip && (!base || !base_any))) continue;
        const uint8_t *m = nullptr;
        if (l.masked && l.mask.stored) {
            mask.resize(T * T);
            region_mask(l.mask, tx * T - l.mask_x, ty * T - l.mask_y, mask.data());
            m = mask.data();
        }
        own.assign(T * T * 4, 0);
        bool any = true;
        if (l.type == 1584) {                                       // paper: one colour everywhere
            for (int i = 0; i < T * T; i++) memcpy(&own[i * 4], l.main, 3), own[i * 4 + 3] = 255;
        } else if (l.folder) {
            if (l.mode == THROUGH && !holds && !l.clip) {           // its layers act on everything below
                if (!m && l.opacity == 256) { group(l.child, tx, ty, dst); continue; }
                memcpy(own.data(), dst, own.size());
                group(l.child, tx, ty, own.data());
                for (int i = 0; i < T * T; i++) {
                    int a = (m ? m[i] : 255) * l.opacity >> 8;
                    int da = dst[i * 4 + 3], oa = own[i * 4 + 3], ra = (oa * a + da * (255 - a) + 127) / 255;
                    if (ra) for (int c = 0; c < 3; c++)
                        dst[i * 4 + c] = uint8_t(std::min(255, (own[i * 4 + c] * oa * a + dst[i * 4 + c] * da * (255 - a) + ra * 127) / (ra * 255)));
                    dst[i * 4 + 3] = uint8_t(ra);
                }
                continue;
            }
            group(l.child, tx, ty, own.data());
        } else any = region(l.picture, tx * T - l.x, ty * T - l.y, own.data(), l);
        if (!any) continue;
        if (holds) {
            if (m) for (int i = 0; i < T * T; i++) own[i * 4 + 3] = mul(own[i * 4 + 3], m[i]);
            below.swap(own);
            base_any = true;
        } else blend(l.clip ? below.data() : dst, own.data(), l.mode == THROUGH ? int(NORMAL) : l.mode, l.opacity, m, l.clip);
    }
    finish();
}

// every layer occurs once: false in a damaged file
bool ClipFile::Private::tree(int64_t first, int depth, std::set<int64_t> &seen) const
{
    for (int64_t id = first; id;) {
        auto it = layers.find(id);
        if (it == layers.end()) return true;
        if (depth > 100 || !seen.insert(id).second) return false;
        if (it->second.folder && !tree(it->second.child, depth + 1, seen)) return false;
        id = it->second.next;
    }
    return true;
}

std::string ClipFile::Private::unsupported(int64_t first) const
{
    for (int64_t id = first; id;) {
        auto it = layers.find(id);
        if (it == layers.end()) return "missing layer";
        const Layer &l = it->second;
        id = l.next;
        if (!l.visible || !l.opacity) continue;
        if (!known(l.mode)) return "blend mode " + std::to_string(l.mode);
        if (l.type == 4098 || l.type == 4096) return "correction layer";
        if (l.effect) return "layer effect";
        if (l.masked && !l.mask.stored) return "comic frame";
        if (!l.folder && l.type != 1584 && !l.picture.stored) return "text, vector or 3D layer";
        if (l.folder) {
            std::string inside = unsupported(l.child);
            if (!inside.empty()) return inside;
        }
    }
    return "";
}

bool ClipFile::Private::load(ClipFile &c)
{
    {
        Query q(db, "select * from Canvas");
        if (!q.row()) return false;
        c.width = int(q.num("CanvasWidth")), c.height = int(q.num("CanvasHeight"));
        root = q.num("CanvasRootFolder");
    }
    Query v(db, "select * from CanvasPreview");
    if (v.row()) {
        Span d = v.blob("ImageData");
        c.preview.assign(d.data, d.data + d.size);
        c.preview_width = int(v.num("ImageWidth")), c.preview_height = int(v.num("ImageHeight"));
    }
    return c.width > 0 && c.height > 0 && c.width <= 100000 && c.height <= 100000;
}

ClipFile::ClipFile() : p(new Private) {}
ClipFile::~ClipFile() = default;

std::unique_ptr<ClipFile> ClipFile::open(const std::string &path)
{
    std::unique_ptr<ClipFile> c(new ClipFile);
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return nullptr;
    if (!fstat(fd, &st) && st.st_size > 40) {
        void *m = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m != MAP_FAILED) c->p->file = (const uint8_t *)m, c->p->size = st.st_size, c->p->mapped = true;
    }
    close(fd);
    if (!c->p->file || !c->p->index() || !c->p->load(*c)) return nullptr;
    return c;
}

namespace {

struct Map { int w, h; std::vector<uint8_t> v; Map(int w, int h) : w(w), h(h), v(size_t(w) * h) {} };

template <class F> Map around(const Map &m, int r, F f)         // smallest or largest value within r points
{
    Map a(m.w, m.h), b(m.w, m.h);
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++) {
            uint8_t v = m.v[size_t(y) * m.w + x];
            for (int i = std::max(0, x - r); i <= std::min(m.w - 1, x + r); i++) v = f(v, m.v[size_t(y) * m.w + i]);
            a.v[size_t(y) * m.w + x] = v;
        }
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++) {
            uint8_t v = a.v[size_t(y) * m.w + x];
            for (int i = std::max(0, y - r); i <= std::min(m.h - 1, y + r); i++) v = f(v, a.v[size_t(i) * m.w + x]);
            b.v[size_t(y) * m.w + x] = v;
        }
    return b;
}

Map mean(const Map &m, int r)
{
    Map a(m.w, m.h), b(m.w, m.h);
    auto line = [r](const uint8_t *s, uint8_t *d, int n, int step) {
        int sum = 0;
        for (int i = -r; i < n; i++) {
            if (i + r < n) sum += s[size_t(i + r) * step];
            if (i - r - 1 >= 0) sum -= s[size_t(i - r - 1) * step];
            if (i >= 0) d[size_t(i) * step] = uint8_t(sum / (2 * r + 1));
        }
    };
    for (int y = 0; y < m.h; y++) line(&m.v[size_t(y) * m.w], &a.v[size_t(y) * m.w], m.w, 1);
    for (int x = 0; x < m.w; x++) line(&a.v[x], &b.v[x], m.h, m.w);
    return b;
}

uint8_t low(uint8_t a, uint8_t b) { return std::min(a, b); }
uint8_t high(uint8_t a, uint8_t b) { return std::max(a, b); }

template <class F> void parallel(int n, F f)
{
    std::atomic<int> next{0};
    auto work = [&] { for (int i; (i = next++) < n;) f(i); };
    std::vector<std::thread> threads;
    for (unsigned i = 1; i < std::clamp(std::thread::hardware_concurrency(), 1u, 16u); i++) threads.emplace_back(work);
    work();
    for (auto &t : threads) t.join();
}

} // namespace

std::unique_ptr<ClipFile> ClipFile::open(const void *data, size_t size)
{
    std::unique_ptr<ClipFile> c(new ClipFile);
    c->p->file = (const uint8_t *)data, c->p->size = size;
    if (!data || !c->p->index() || !c->p->load(*c)) return nullptr;
    return c;
}

bool ClipFile::render(uint8_t *out, size_t stride)
{
    if (p->layers.empty()) {
        Query q(p->db, "select * from Layer");
        while (q.row()) {
            Layer l;
            l.id = q.num("MainId"), l.next = q.num("LayerNextIndex"), l.child = q.num("LayerFirstChildIndex");
            l.type = int(q.num("LayerType")), l.folder = int(q.num("LayerFolder")), l.mode = int(q.num("LayerComposite")), l.opacity = int(q.num("LayerOpacity", 256));
            int64_t shown = q.num("LayerVisibility");
            l.visible = shown & 1, l.clip = q.num("LayerClip") != 0;
            l.x = int(q.num("LayerOffsetX") + q.num("LayerRenderOffscrOffsetX")), l.y = int(q.num("LayerOffsetY") + q.num("LayerRenderOffscrOffsetY"));
            l.mask_x = int(q.num("LayerMaskOffsetX") + q.num("LayerMaskOffscrOffsetX")), l.mask_y = int(q.num("LayerMaskOffsetY") + q.num("LayerMaskOffscrOffsetY"));
            const char *names[2][3] = {{"DrawColorMainRed", "DrawColorMainGreen", "DrawColorMainBlue"}, {"DrawColorSubRed", "DrawColorSubGreen", "DrawColorSubBlue"}};
            for (int i = 0; i < 3; i++) l.main[i] = uint8_t(uint32_t(q.num(names[0][i])) >> 24), l.sub[i] = uint8_t(uint32_t(q.num(names[1][i])) >> 24);
            l.colour = l.type != 1584 && q.num("DrawColorEnable");
            l.effect = q.blob("LayerEffectInfo").size > 0;
            if (l.visible) {
                if (!l.folder && l.type != 1584) l.picture = p->tiles(q.num("LayerRenderMipmap"));
                if (shown & 2) l.mask = p->tiles(q.num("LayerLayerMaskMipmap")), l.masked = l.mask.w > 0;
            }
            p->layers[l.id] = std::move(l);
        }
    }
    auto r = p->layers.find(p->root);
    if (r == p->layers.end()) { why = "no layers"; return false; }
    std::set<int64_t> seen;
    if (!p->tree(r->second.child, 0, seen)) { why = "damaged"; return false; }
    why = p->unsupported(r->second.child);
    int nx = (width + T - 1) / T, ny = (height + T - 1) / T;
    parallel(nx * ny, [&](int k) {
        static thread_local std::vector<uint8_t> t(T * T * 4);
        int tx = k % nx, ty = k / nx;
        std::fill(t.begin(), t.end(), 0);
        p->group(r->second.child, tx, ty, t.data());
        size_t bytes = size_t(std::min(T, width - tx * T)) * 4;
        for (int y = 0; y < std::min(T, height - ty * T); y++) memcpy(out + (size_t(ty) * T + y) * stride + size_t(tx) * T * 4, &t[size_t(y) * T * 4], bytes);
    });
    return why.empty();
}

double ClipFile::complete(uint8_t *picture, size_t stride, const uint8_t *small, size_t small_stride) const
{
    const int w = preview_width, h = preview_height;
    if (w <= 0 || h <= 0) return 0;
    std::vector<Map> marks(4, Map(w, h));
    parallel(4, [&](int c) {                        // R G B on white, and the opacity
        Map a(w, h), b(w, h);
        for (int y = 0; y < h; y++) {
            int y0 = int(int64_t(y) * height / h), y1 = std::max(y0 + 1, int(int64_t(y + 1) * height / h));
            for (int x = 0; x < w; x++) {
                int x0 = int(int64_t(x) * width / w), x1 = std::max(x0 + 1, int(int64_t(x + 1) * width / w));
                int64_t sum = 0;
                for (int j = y0; j < y1; j++)
                    for (int i = x0; i < x1; i++) {
                        const uint8_t *q = picture + size_t(j) * stride + size_t(i) * 4;
                        sum += c < 3 ? q[c] * q[3] + 255 * (255 - q[3]) : q[3] * 255;
                    }
                const uint8_t *q = small + size_t(y) * small_stride + size_t(x) * 4;
                a.v[size_t(y) * w + x] = uint8_t(sum / (int64_t(x1 - x0) * (y1 - y0) * 255));
                b.v[size_t(y) * w + x] = uint8_t((c < 3 ? q[c] * q[3] + 255 * (255 - q[3]) : q[3] * 255) / 255);
            }
        }
        // different: a value that does not occur within two points in the other picture, so the way of scaling is no matter
        Map al = around(a, 2, low), ah = around(a, 2, high), bl = around(b, 2, low), bh = around(b, 2, high);
        for (size_t i = 0; i < a.v.size(); i++)
            marks[c].v[i] = b.v[i] + 10 < al.v[i] || b.v[i] > ah.v[i] + 10 || a.v[i] + 10 < bl.v[i] || a.v[i] > bh.v[i] + 10 ? 252 : 0;
    });
    for (size_t i = 0; i < marks[0].v.size(); i++) marks[0].v[i] |= marks[1].v[i] | marks[2].v[i] | marks[3].v[i];
    Map m = mean(marks[0], 1);                      // three of nine together, not single points
    size_t count = 0;
    for (auto &v : m.v) v = v >= 84 ? 255 : 0, count += v > 0;
    if (!count) return 0;
    m = mean(around(m, 6, high), 3);
    double share = 0;
    for (auto v : m.v) share += v;
    share /= 255. * m.v.size();
    if (why.empty() && share < .25) return 0;       // nothing is missing: thin lines that were scaled in another way
    bool all = share > .6;                          // a mixture of both would only look patchy
    parallel(height, [&](int y) {
        double v = (y + .5) * h / height - .5;
        int y0 = std::clamp(int(std::floor(v)), 0, h - 1), y1 = std::min(h - 1, y0 + 1);
        int fy = int(std::clamp(v - y0, 0., 1.) * 256);
        uint8_t *q = picture + size_t(y) * stride;
        for (int x = 0; x < width; x++, q += 4) {
            double u = (x + .5) * w / width - .5;
            int x0 = std::clamp(int(std::floor(u)), 0, w - 1), x1 = std::min(w - 1, x0 + 1), fx = int(std::clamp(u - x0, 0., 1.) * 256);
            int f[4] = {(256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy};
            size_t at[4] = {size_t(y0) * w + x0, size_t(y0) * w + x1, size_t(y1) * w + x0, size_t(y1) * w + x1};
            int k = 0, a = 0, s[3] = {};
            for (int i = 0; i < 4; i++) k += m.v[at[i]] * f[i];
            k = all ? 255 : k >> 16;
            if (!k) continue;
            for (int i = 0; i < 4; i++) {
                const uint8_t *e = small + (at[i] / w) * small_stride + (at[i] % w) * 4;
                int o = (e[3] * f[i]) >> 8;
                a += o;
                for (int c = 0; c < 3; c++) s[c] += e[c] * o;
            }
            int ea = a >> 8, ra = (ea * k + q[3] * (255 - k) + 127) / 255;
            if (ra) for (int c = 0; c < 3; c++) {
                int e = a ? s[c] / a : 0;
                q[c] = uint8_t(std::min(255, (e * ea * k + q[c] * q[3] * (255 - k) + ra * 127) / (ra * 255)));
            }
            q[3] = uint8_t(ra);
        }
    });
    return all ? 1 : share;
}
