// Reads what is drawn on a PDF page as a CadDrawing: every stroked or filled
// path as polylines, in paper points, by the PDF's own layers (optional
// content groups) when it has them, else by color. A plan printed to PDF from
// AutoCAD, Vectorworks or a scanner's vector export, laid under the plan.
//
// Its own small reader, not a library: the objects, the Flate, ASCIIHex and
// ASCII85 filters, object streams, forms; text, images and shadings are only
// counted. Encrypted files are refused.

#include "cad.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>

#include <cmath>
#include <map>
#include <memory>
#include <numeric>
#include <vector>

namespace {

// ---------------------------------------------------------------- values

struct Value;
using Dict = std::vector<std::pair<QByteArray, Value>>;

struct Value {
    enum Kind : quint8 { Null, Bool, Number, String, Name, Array, DictKind, Ref, Keyword };
    Kind kind = Null;
    double number = 0;
    QByteArray bytes; // a string's, a name's (without its /), a keyword's
    std::shared_ptr<std::vector<Value>> array;
    std::shared_ptr<Dict> dict;
    int ref = 0;

    bool isNull() const { return kind == Null; }
    bool isName(const char *n) const { return kind == Name && bytes == n; }
    const Value *get(const char *key) const {
        if (kind != DictKind)
            return nullptr;
        for (const auto &[k, v] : *dict)
            if (k == key)
                return &v;
        return nullptr;
    }
    qsizetype size() const { return kind == Array ? qsizetype(array->size()) : 0; }
    const Value &at(qsizetype i) const {
        static const Value none;
        return kind == Array && i >= 0 && i < qsizetype(array->size()) ? (*array)[size_t(i)] : none;
    }
};

bool isWhite(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
bool isDelimiter(char c) {
    return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

// Reads values one after another from bytes: a file's objects or a content stream.
class Lexer {
public:
    Lexer(const QByteArray &data, qsizetype pos = 0) : d(data), p(pos) {}
    qsizetype pos() const { return p; }
    void seek(qsizetype at) { p = at; }
    bool atEnd() { skip(); return p >= d.size(); }

    void skip() {
        while (p < d.size()) {
            if (isWhite(d[p]))
                ++p;
            else if (d[p] == '%')
                while (p < d.size() && d[p] != '\n' && d[p] != '\r')
                    ++p;
            else
                break;
        }
    }

    // The next value; numbers followed by "G R" become a reference when `refs`.
    Value next(bool refs = true) {
        skip();
        Value v;
        if (p >= d.size())
            return v;
        const char c = d[p];
        if (c == '/') {
            ++p;
            v.kind = Value::Name;
            while (p < d.size() && !isWhite(d[p]) && !isDelimiter(d[p])) {
                if (d[p] == '#' && p + 2 < d.size()) {
                    v.bytes += QByteArray::fromHex(d.mid(p + 1, 2)).left(1);
                    p += 3;
                } else
                    v.bytes += d[p++];
            }
            return v;
        }
        if (c == '(') {
            v.kind = Value::String;
            v.bytes = literal();
            return v;
        }
        if (c == '<' && p + 1 < d.size() && d[p + 1] == '<') {
            p += 2;
            v.kind = Value::DictKind;
            v.dict = std::make_shared<Dict>();
            while (true) {
                skip();
                if (p >= d.size())
                    break;
                if (d[p] == '>' && p + 1 < d.size() && d[p + 1] == '>') {
                    p += 2;
                    break;
                }
                Value key = next(false);
                if (key.kind != Value::Name) {
                    if (key.isNull())
                        break;
                    continue;
                }
                v.dict->emplace_back(key.bytes, next(refs));
            }
            return v;
        }
        if (c == '<') {
            ++p;
            QByteArray hex;
            while (p < d.size() && d[p] != '>')
                hex += d[p++];
            ++p;
            v.kind = Value::String;
            hex = hex.simplified().replace(' ', "");
            if (hex.size() % 2)
                hex += '0';
            v.bytes = QByteArray::fromHex(hex);
            return v;
        }
        if (c == '[') {
            ++p;
            v.kind = Value::Array;
            v.array = std::make_shared<std::vector<Value>>();
            while (true) {
                skip();
                if (p >= d.size())
                    break;
                if (d[p] == ']') {
                    ++p;
                    break;
                }
                Value item = next(refs);
                if (item.isNull() && p >= d.size())
                    break;
                v.array->push_back(item);
            }
            return v;
        }
        if (c == ']' || c == '>' || c == ')' || c == '{' || c == '}') {
            ++p; // stray
            v.kind = Value::Keyword;
            v.bytes = QByteArray(1, c);
            return v;
        }
        // A number or a keyword.
        const qsizetype start = p;
        while (p < d.size() && !isWhite(d[p]) && !isDelimiter(d[p]))
            ++p;
        const QByteArray word = d.mid(start, p - start);
        bool ok = false;
        const double n = word.toDouble(&ok);
        if (ok || (!word.isEmpty() && (word[0] == '-' || word[0] == '+' || word[0] == '.' || (word[0] >= '0' && word[0] <= '9')))) {
            v.kind = Value::Number;
            v.number = ok ? n : 0;
            if (refs && ok && word.indexOf('.') < 0 && n >= 0) {
                // "12 0 R"
                const qsizetype back = p;
                skip();
                const qsizetype g = p;
                while (p < d.size() && d[p] >= '0' && d[p] <= '9')
                    ++p;
                if (p > g) {
                    skip();
                    if (p < d.size() && d[p] == 'R' && (p + 1 >= d.size() || isWhite(d[p + 1]) || isDelimiter(d[p + 1]))) {
                        ++p;
                        v.kind = Value::Ref;
                        v.ref = int(n);
                        return v;
                    }
                }
                p = back;
            }
            return v;
        }
        if (word == "true" || word == "false") {
            v.kind = Value::Bool;
            v.number = word == "true";
            return v;
        }
        if (word == "null")
            return v;
        if (word.isEmpty()) {
            ++p;
            return v;
        }
        v.kind = Value::Keyword;
        v.bytes = word;
        return v;
    }

    const QByteArray &data() const { return d; }

private:
    QByteArray literal() {
        QByteArray out;
        ++p; // (
        int depth = 1;
        while (p < d.size()) {
            char c = d[p++];
            if (c == '\\' && p < d.size()) {
                c = d[p++];
                switch (c) {
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case '\r':
                    if (p < d.size() && d[p] == '\n')
                        ++p;
                    break;
                case '\n': break;
                default:
                    if (c >= '0' && c <= '7') {
                        int n = c - '0';
                        for (int i = 0; i < 2 && p < d.size() && d[p] >= '0' && d[p] <= '7'; ++i)
                            n = n * 8 + (d[p++] - '0');
                        out += char(n);
                    } else
                        out += c;
                }
                continue;
            }
            if (c == '(')
                ++depth;
            else if (c == ')' && --depth == 0)
                break;
            out += c;
        }
        return out;
    }

    const QByteArray &d;
    qsizetype p;
};

// ---------------------------------------------------------------- filters

// zlib's stream, through Qt's own inflate (qUncompress wants the size first).
QByteArray inflate(const QByteArray &in) {
    for (quint32 guess : {quint32(in.size()) * 8 + 1024, quint32(in.size()) * 64 + 65536, quint32(256u << 20)}) {
        QByteArray framed(4, '\0');
        qToBigEndian(guess, framed.data());
        framed += in;
        QByteArray out = qUncompress(framed);
        if (!out.isEmpty())
            return out;
    }
    return {};
}

QByteArray asciiHex(const QByteArray &in) {
    QByteArray hex;
    for (char c : in) {
        if (c == '>')
            break;
        if (!isWhite(c))
            hex += c;
    }
    if (hex.size() % 2)
        hex += '0';
    return QByteArray::fromHex(hex);
}

QByteArray ascii85(const QByteArray &in) {
    QByteArray out;
    quint32 tuple = 0;
    int count = 0;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '~')
            break;
        if (isWhite(c) || (c == '<' && i == 0))
            continue;
        if (c == 'z' && count == 0) {
            out.append(4, '\0');
            continue;
        }
        if (c < '!' || c > 'u')
            continue;
        tuple = tuple * 85 + quint32(c - '!');
        if (++count == 5) {
            for (int s = 24; s >= 0; s -= 8)
                out += char(tuple >> s);
            tuple = 0;
            count = 0;
        }
    }
    if (count > 1) {
        for (int i = count; i < 5; ++i)
            tuple = tuple * 85 + 84;
        for (int i = 0; i < count - 1; ++i)
            out += char(tuple >> (24 - 8 * i));
    }
    return out;
}

// PNG predictors (an object stream's or a cross-reference stream's).
QByteArray unpredict(const QByteArray &in, const Value *parms) {
    const Value *pred = parms ? parms->get("Predictor") : nullptr;
    if (!pred || pred->number < 10)
        return in;
    const Value *cols = parms->get("Columns");
    const int columns = cols ? int(cols->number) : 1;
    const int row = columns + 1;
    QByteArray out;
    QByteArray prev(columns, '\0');
    for (qsizetype at = 0; at + row <= in.size(); at += row) {
        const int type = quint8(in[at]);
        QByteArray cur = in.mid(at + 1, columns);
        for (int i = 0; i < columns; ++i) {
            const int left = i > 0 ? quint8(cur[i - 1]) : 0, up = quint8(prev[i]), ul = i > 0 ? quint8(prev[i - 1]) : 0;
            int v = quint8(cur[i]);
            switch (type) {
            case 1: v += left; break;
            case 2: v += up; break;
            case 3: v += (left + up) / 2; break;
            case 4: {
                const int pp = left + up - ul, pa = std::abs(pp - left), pb = std::abs(pp - up), pc = std::abs(pp - ul);
                v += pa <= pb && pa <= pc ? left : pb <= pc ? up : ul;
                break;
            }
            default: break;
            }
            cur[i] = char(v);
        }
        out += cur;
        prev = cur;
    }
    return out;
}

// ---------------------------------------------------------------- the file

class Document {
public:
    explicit Document(const QByteArray &data) : d(data) {}

    QString error;

    bool open() {
        const qsizetype head = d.indexOf("%PDF");
        if (head < 0 || head > 1024) {
            error = QStringLiteral("not a PDF");
            return false;
        }
        scan();
        // Objects packed in object streams, unless written out on their own too.
        const QList<int> numbers = offsets.keys();
        for (int n : numbers) {
            const Value v = object(n);
            if (v.get("Type") && v.get("Type")->isName("ObjStm"))
                unpackStream(n);
        }
        static const QRegularExpression encrypt(QStringLiteral("/Encrypt\\s*(\\d+\\s+\\d+\\s+R|<<)"));
        if (QString::fromLatin1(trailerBytes()).contains(encrypt)) {
            error = QStringLiteral("encrypted");
            return false;
        }
        root = findRoot();
        if (root.kind != Value::DictKind) {
            error = QStringLiteral("no pages found");
            return false;
        }
        return true;
    }

    // An object by number, its stream (if any) decoded into `stream`.
    Value object(int n, QByteArray *stream = nullptr) {
        if (auto it = packed.constFind(n); it != packed.cend())
            return *it;
        const auto it = offsets.constFind(n);
        if (it == offsets.cend())
            return {};
        Lexer lex(d, *it);
        lex.next(false);
        lex.next(false);
        lex.next(false); // n g obj
        Value v = lex.next();
        if (stream && v.kind == Value::DictKind) {
            lex.skip();
            const qsizetype at = lex.pos();
            if (d.mid(at, 6) == "stream") {
                qsizetype start = at + 6;
                if (start < d.size() && d[start] == '\r')
                    ++start;
                if (start < d.size() && d[start] == '\n')
                    ++start;
                qsizetype length = -1;
                if (const Value *l = v.get("Length")) {
                    const Value len = resolve(*l);
                    if (len.kind == Value::Number)
                        length = qsizetype(len.number);
                }
                if (length < 0 || start + length > d.size() || d.indexOf("endstream", start + length) > start + length + 32) {
                    const qsizetype end = d.indexOf("endstream", start);
                    length = end < 0 ? d.size() - start : end - start;
                }
                *stream = decode(v, d.mid(start, length));
            }
        }
        return v;
    }

    Value resolve(const Value &v, QByteArray *stream = nullptr, int depth = 0) {
        if (v.kind != Value::Ref || depth > 16)
            return v;
        Value o = object(v.ref, stream);
        return o.kind == Value::Ref ? resolve(o, stream, depth + 1) : o;
    }
    Value resolved(const Value *v) { return v ? resolve(*v) : Value(); }
    QByteArray streamOf(const Value &v) {
        QByteArray s;
        if (v.kind == Value::Ref)
            resolve(v, &s);
        return s;
    }

    // The pages, in order, each with what it inherits.
    struct Page {
        Value dict;
        Value resources;
        QRectF box;
        int rotate = 0;
    };
    QList<Page> pages() {
        QList<Page> out;
        const Value tree = resolved(root.get("Pages"));
        walk(tree, Value(), QRectF(0, 0, 612, 792), 0, &out, 0);
        return out;
    }

    // Its optional content groups: object number → name, and those off at first.
    QHash<int, QString> groupNames;
    QSet<int> groupsOff;
    void readGroups() {
        const Value props = resolved(root.get("OCProperties"));
        const Value ocgs = resolved(props.get("OCGs"));
        for (qsizetype i = 0; i < ocgs.size(); ++i) {
            const Value &ref = ocgs.at(i);
            const Value g = resolve(ref);
            const Value name = resolved(g.get("Name"));
            if (ref.kind == Value::Ref)
                groupNames.insert(ref.ref, text(name.bytes));
        }
        const Value dflt = resolved(props.get("D"));
        const Value off = resolved(dflt.get("OFF"));
        for (qsizetype i = 0; i < off.size(); ++i)
            if (off.at(i).kind == Value::Ref)
                groupsOff.insert(off.at(i).ref);
    }

    // A PDF text string: UTF-16 with its mark, else Latin 1 near enough.
    static QString text(const QByteArray &b) {
        if (b.startsWith("\xfe\xff")) {
            QString s;
            for (qsizetype i = 2; i + 1 < b.size(); i += 2)
                s += QChar(char16_t((quint8(b[i]) << 8) | quint8(b[i + 1])));
            return s;
        }
        if (b.startsWith("\xef\xbb\xbf"))
            return QString::fromUtf8(b.mid(3));
        return QString::fromLatin1(b);
    }

private:
    void scan() {
        static const QRegularExpression head(QStringLiteral("(\\d+)\\s+(\\d+)\\s+obj\\b"));
        const QString text = QString::fromLatin1(d);
        qsizetype from = 0;
        while (true) {
            const QRegularExpressionMatch m = head.match(text, from);
            if (!m.hasMatch())
                break;
            const int n = m.captured(1).toInt();
            const qsizetype at = m.capturedStart();
            // Not the tail of a longer number.
            if (at > 0 && d[at - 1] >= '0' && d[at - 1] <= '9') {
                from = m.capturedEnd();
                continue;
            }
            offsets.insert(n, at); // a later one updates an earlier one
            // Past its stream, whose bytes could look like anything.
            Lexer lex(d, m.capturedEnd());
            const Value v = lex.next();
            lex.skip();
            qsizetype next = lex.pos();
            if (v.kind == Value::DictKind && d.mid(next, 6) == "stream") {
                qsizetype length = -1;
                if (const Value *l = v.get("Length"); l && l->kind == Value::Number)
                    length = qsizetype(l->number);
                const qsizetype end = d.indexOf("endstream", length > 0 ? std::min(d.size(), next + 6 + length) : next);
                next = end < 0 ? d.size() : end;
            }
            if (v.kind == Value::DictKind && v.get("Type") && v.get("Type")->isName("XRef"))
                xrefDicts.append(v);
            from = std::max(next, m.capturedEnd());
        }
    }

    void unpackStream(int n) {
        QByteArray s;
        const Value v = object(n, &s);
        const int count = int(resolved(v.get("N")).number), first = int(resolved(v.get("First")).number);
        Lexer lex(s);
        QList<QPair<int, int>> entries;
        for (int i = 0; i < count; ++i) {
            const Value num = lex.next(false), off = lex.next(false);
            entries.append({int(num.number), int(off.number)});
        }
        for (const auto &[num, off] : entries) {
            if (offsets.contains(num) || packed.contains(num))
                continue;
            Lexer at(s, first + off);
            packed.insert(num, at.next());
        }
    }

    QByteArray trailerBytes() const {
        const qsizetype at = d.lastIndexOf("trailer");
        QByteArray out = at >= 0 ? d.mid(at, 4096) : QByteArray();
        // Cross-reference streams hold the trailer's keys.
        for (const Value &x : xrefDicts)
            if (x.get("Encrypt"))
                out += " /Encrypt <<";
        return out;
    }

    Value findRoot() {
        qsizetype at = d.lastIndexOf("trailer");
        while (at >= 0) {
            Lexer lex(d, at + 7);
            const Value t = lex.next();
            if (const Value *r = t.get("Root")) {
                const Value v = resolve(*r);
                if (v.kind == Value::DictKind)
                    return v;
            }
            at = d.lastIndexOf("trailer", at - 1);
        }
        for (qsizetype i = xrefDicts.size() - 1; i >= 0; --i)
            if (const Value *r = xrefDicts[i].get("Root")) {
                const Value v = resolve(*r);
                if (v.kind == Value::DictKind)
                    return v;
            }
        // A broken file: the catalog itself.
        for (auto it = offsets.cbegin(); it != offsets.cend(); ++it) {
            const Value v = object(it.key());
            if (v.get("Type") && v.get("Type")->isName("Catalog"))
                return v;
        }
        return {};
    }

    void walk(const Value &node, Value resources, QRectF box, int rotate, QList<Page> *out, int depth) {
        if (node.kind != Value::DictKind || depth > 32)
            return;
        if (const Value *r = node.get("Resources"))
            resources = resolve(*r);
        for (const char *key : {"MediaBox", "CropBox"}) {
            const Value b = resolved(node.get(key));
            if (b.size() == 4) {
                const double x1 = resolve(b.at(0)).number, y1 = resolve(b.at(1)).number, x2 = resolve(b.at(2)).number,
                             y2 = resolve(b.at(3)).number;
                const QRectF r = QRectF(QPointF(x1, y1), QPointF(x2, y2)).normalized();
                // The crop box within the media box.
                box = QByteArray(key) == "CropBox" ? r.intersected(box).isEmpty() ? box : r.intersected(box) : r;
            }
        }
        if (const Value *r = node.get("Rotate"))
            rotate = int(resolve(*r).number);
        const Value kids = resolved(node.get("Kids"));
        if (node.get("Type") && node.get("Type")->isName("Page")) {
            out->append({node, resources, box, ((rotate % 360) + 360) % 360});
            return;
        }
        for (qsizetype i = 0; i < kids.size(); ++i)
            walk(resolve(kids.at(i)), resources, box, rotate, out, depth + 1);
    }

    QByteArray decode(const Value &dict, QByteArray data) {
        const Value filters = resolved(dict.get("Filter"));
        const Value parms = resolved(dict.get("DecodeParms"));
        QList<Value> list, parmList;
        if (filters.kind == Value::Name) {
            list.append(filters);
            parmList.append(parms);
        } else
            for (qsizetype i = 0; i < filters.size(); ++i) {
                list.append(filters.at(i));
                parmList.append(parms.kind == Value::Array ? resolve(parms.at(i)) : Value());
            }
        for (qsizetype i = 0; i < list.size(); ++i) {
            const QByteArray &f = list[i].bytes;
            if (f == "FlateDecode" || f == "Fl")
                data = unpredict(inflate(data), parmList[i].kind == Value::DictKind ? &parmList[i] : nullptr);
            else if (f == "ASCIIHexDecode" || f == "AHx")
                data = asciiHex(data);
            else if (f == "ASCII85Decode" || f == "A85")
                data = ascii85(data);
            else
                return {}; // an image's DCT, LZW…: nothing drawn is lost
        }
        return data;
    }

    const QByteArray &d;
    QHash<int, qsizetype> offsets;
    QHash<int, Value> packed;
    QList<Value> xrefDicts;
    Value root;
};

// ---------------------------------------------------------------- drawing

// A path as found: its subpaths in page points, its color and layer.
struct Found {
    QPolygonF points;
    bool closed = false;
    bool dashed = false;
    QRgb color = 0xff000000;
    QString group; // its optional content group's name, or empty
};

QRgb cmyk(double c, double m, double y, double k) {
    auto ch = [&](double v) { return int(std::lround(255 * (1 - std::min(1.0, v + k)))); };
    return qRgb(ch(c), ch(m), ch(y));
}

struct ColorSpace {
    int components = 1;
    enum Kind { Gray, Rgb, Cmyk, Other, Pattern } kind = Gray;
};

struct State {
    QTransform ctm;
    QRgb stroke = 0xff000000, fill = 0xff000000;
    ColorSpace strokeSpace, fillSpace;
    bool dashed = false;
};

class Painter {
public:
    Painter(Document &doc, QList<Found> *out) : doc(doc), out(out) {}

    int texts = 0, images = 0, shadings = 0, clipped = 0;
    QHash<QString, int> unread;

    void run(const QByteArray &content, const Value &resources, State state, int depth) {
        if (depth > 12)
            return;
        Lexer lex(content);
        QList<Value> operands;
        QList<State> stack;
        QList<QPolygonF> subpaths;
        QList<bool> closedFlags;
        QPolygonF current;
        QPointF last;
        bool inText = false;
        auto endSub = [&](bool close) {
            if (current.size() > 1) {
                subpaths.append(current);
                closedFlags.append(close);
            }
            current.clear();
        };
        auto num = [&](int i) { return i < operands.size() ? operands[i].number : 0.0; };
        auto curve = [&](QPointF c1, QPointF c2, QPointF to) {
            const QPointF from = last;
            // Enough points that it looks round at any zoom the plan has.
            const double reach = QLineF(from, c1).length() + QLineF(c1, c2).length() + QLineF(c2, to).length();
            const int steps = std::clamp(int(reach / 2), 4, 32);
            for (int i = 1; i <= steps; ++i) {
                const double t = double(i) / steps, u = 1 - t;
                current << u * u * u * from + 3 * u * u * t * c1 + 3 * u * t * t * c2 + t * t * t * to;
            }
            last = to;
        };
        auto paint = [&](bool stroke, bool fill, bool close) {
            if (close && !current.isEmpty())
                endSub(true);
            else
                endSub(false);
            for (qsizetype i = 0; i < subpaths.size(); ++i) {
                Found f;
                f.closed = closedFlags[i] || (fill && !stroke);
                f.color = stroke ? state.stroke : state.fill;
                f.dashed = stroke && state.dashed;
                f.group = groupNow();
                // White fills are the paper (and a sheet's white boxes): left out.
                if (!stroke && qRed(f.color) > 245 && qGreen(f.color) > 245 && qBlue(f.color) > 245)
                    continue;
                f.points.reserve(subpaths[i].size());
                for (const QPointF &q : std::as_const(subpaths[i]))
                    f.points << state.ctm.map(q);
                out->append(f);
            }
            subpaths.clear();
            closedFlags.clear();
            current.clear();
        };
        auto setColor = [&](bool stroking) {
            ColorSpace &space = stroking ? state.strokeSpace : state.fillSpace;
            QRgb &color = stroking ? state.stroke : state.fill;
            QList<double> n;
            for (const Value &v : std::as_const(operands))
                if (v.kind == Value::Number)
                    n.append(v.number);
            if (space.kind == ColorSpace::Pattern || n.isEmpty())
                return;
            if (space.kind == ColorSpace::Rgb && n.size() >= 3)
                color = qRgb(int(255 * n[0] + 0.5), int(255 * n[1] + 0.5), int(255 * n[2] + 0.5));
            else if (space.kind == ColorSpace::Cmyk && n.size() >= 4)
                color = cmyk(n[0], n[1], n[2], n[3]);
            else if (space.kind == ColorSpace::Gray)
                color = qRgb(int(255 * n[0] + 0.5), int(255 * n[0] + 0.5), int(255 * n[0] + 0.5));
            else // a spot color's tint: darker the more of it
                color = qRgb(int(255 * (1 - n[0])), int(255 * (1 - n[0])), int(255 * (1 - n[0])));
        };

        while (!lex.atEnd()) {
            Value v = lex.next(false);
            if (v.kind != Value::Keyword) {
                operands.append(std::move(v));
                if (operands.size() > 64)
                    operands.removeFirst();
                continue;
            }
            const QByteArray &op = v.bytes;
            const char c0 = op.isEmpty() ? 0 : op[0];
            if (op == "m") {
                endSub(false);
                last = QPointF(num(0), num(1));
                current << last;
            } else if (op == "l") {
                last = QPointF(num(0), num(1));
                if (current.isEmpty())
                    current << last;
                else
                    current << last;
            } else if (op == "c") {
                if (current.isEmpty())
                    current << last;
                curve(QPointF(num(0), num(1)), QPointF(num(2), num(3)), QPointF(num(4), num(5)));
            } else if (op == "v") {
                if (current.isEmpty())
                    current << last;
                curve(last, QPointF(num(0), num(1)), QPointF(num(2), num(3)));
            } else if (op == "y") {
                if (current.isEmpty())
                    current << last;
                const QPointF to(num(2), num(3));
                curve(QPointF(num(0), num(1)), to, to);
            } else if (op == "h") {
                if (!current.isEmpty()) {
                    const QPointF start = current.first();
                    endSub(true);
                    last = start;
                }
            } else if (op == "re") {
                endSub(false);
                const double x = num(0), y = num(1), w = num(2), h = num(3);
                subpaths.append(QPolygonF({QPointF(x, y), QPointF(x + w, y), QPointF(x + w, y + h), QPointF(x, y + h)}));
                closedFlags.append(true);
                last = QPointF(x, y);
            } else if (op == "S") {
                paint(true, false, false);
            } else if (op == "s") {
                paint(true, false, true);
            } else if (op == "f" || op == "F" || op == "f*") {
                paint(false, true, true);
            } else if (op == "B" || op == "B*") {
                paint(true, true, false);
            } else if (op == "b" || op == "b*") {
                paint(true, true, true);
            } else if (op == "n") {
                subpaths.clear();
                closedFlags.clear();
                current.clear();
            } else if (op == "W" || op == "W*") {
                ++clipped;
            } else if (op == "q") {
                stack.append(state);
            } else if (op == "Q") {
                if (!stack.isEmpty())
                    state = stack.takeLast();
            } else if (op == "cm") {
                state.ctm = QTransform(num(0), num(1), num(2), num(3), num(4), num(5)) * state.ctm;
            } else if (op == "d") {
                state.dashed = !operands.isEmpty() && operands.first().size() > 0;
            } else if (op == "RG") {
                state.strokeSpace = {3, ColorSpace::Rgb};
                setColor(true);
            } else if (op == "rg") {
                state.fillSpace = {3, ColorSpace::Rgb};
                setColor(false);
            } else if (op == "G") {
                state.strokeSpace = {1, ColorSpace::Gray};
                setColor(true);
            } else if (op == "g") {
                state.fillSpace = {1, ColorSpace::Gray};
                setColor(false);
            } else if (op == "K") {
                state.strokeSpace = {4, ColorSpace::Cmyk};
                setColor(true);
            } else if (op == "k") {
                state.fillSpace = {4, ColorSpace::Cmyk};
                setColor(false);
            } else if (op == "CS" || op == "cs") {
                const ColorSpace space = colorSpace(operands.isEmpty() ? Value() : operands.last(), resources);
                QRgb &color = op == "CS" ? state.stroke : state.fill;
                (op == "CS" ? state.strokeSpace : state.fillSpace) = space;
                color = 0xff000000; // each space's initial color is black
            } else if (op == "SC" || op == "SCN") {
                setColor(true);
            } else if (op == "sc" || op == "scn") {
                setColor(false);
            } else if (op == "BT") {
                inText = true;
            } else if (op == "ET") {
                inText = false;
            } else if (op == "Tj" || op == "TJ" || op == "'" || op == "\"") {
                ++texts;
            } else if (op == "Do") {
                if (!operands.isEmpty())
                    doXObject(operands.last().bytes, resources, state, depth);
            } else if (op == "sh") {
                ++shadings;
            } else if (op == "BI") {
                // An inline image: past its data.
                const qsizetype id = content.indexOf("ID", lex.pos());
                qsizetype end = id < 0 ? -1 : id + 2;
                while (end >= 0) {
                    end = content.indexOf("EI", end);
                    if (end < 0 || ((end == 0 || isWhite(content[end - 1])) && (end + 2 >= content.size() || isWhite(content[end + 2]))))
                        break;
                    end += 2;
                }
                lex.seek(end < 0 ? content.size() : end + 2);
                ++images;
            } else if (op == "BDC" || op == "BMC") {
                QString group;
                if (op == "BDC" && operands.size() >= 2 && operands[0].isName("OC"))
                    group = groupOf(operands[1], resources);
                marks.append(group);
            } else if (op == "EMC") {
                if (!marks.isEmpty())
                    marks.removeLast();
            } else if (c0 == 'T' || op == "w" || op == "J" || op == "j" || op == "M" || op == "ri" || op == "i" || op == "gs"
                       || op == "d0" || op == "d1" || op == "MP" || op == "DP" || op == "BX" || op == "EX") {
                // What does not change what is drawn here.
            } else if (op.size() < 4) {
                unread[QString::fromLatin1(op)]++;
            }
            Q_UNUSED(inText)
            operands.clear();
        }
    }

private:
    QString groupNow() const {
        for (qsizetype i = marks.size() - 1; i >= 0; --i)
            if (!marks[i].isEmpty())
                return marks[i];
        return {};
    }

    // A /OC marked content's group: a name in the resources' properties, or the dict itself.
    QString groupOf(const Value &operand, const Value &resources) {
        Value props;
        Value ref;
        if (operand.kind == Value::Name) {
            const Value table = doc.resolved(resources.get("Properties"));
            if (const Value *p = table.get(operand.bytes.constData()))
                ref = *p;
        } else
            ref = operand;
        props = doc.resolve(ref);
        // A membership dict: its first group.
        if (props.get("Type") && props.get("Type")->isName("OCMD")) {
            const Value *g = props.get("OCGs");
            if (g && g->kind == Value::Array && g->size() > 0)
                ref = g->at(0);
            else if (g)
                ref = *g;
            props = doc.resolve(ref);
        }
        if (ref.kind == Value::Ref && doc.groupNames.contains(ref.ref))
            return doc.groupNames.value(ref.ref);
        const Value name = doc.resolved(props.get("Name"));
        return name.kind == Value::String ? Document::text(name.bytes) : QString();
    }

    ColorSpace colorSpace(const Value &name, const Value &resources) {
        if (name.isName("DeviceGray") || name.isName("CalGray") || name.isName("G"))
            return {1, ColorSpace::Gray};
        if (name.isName("DeviceRGB") || name.isName("CalRGB") || name.isName("RGB"))
            return {3, ColorSpace::Rgb};
        if (name.isName("DeviceCMYK") || name.isName("CMYK"))
            return {4, ColorSpace::Cmyk};
        if (name.isName("Pattern"))
            return {1, ColorSpace::Pattern};
        Value cs = name;
        if (name.kind == Value::Name) {
            const Value table = doc.resolved(resources.get("ColorSpace"));
            const Value *found = table.get(name.bytes.constData());
            if (!found)
                return {1, ColorSpace::Gray};
            cs = doc.resolve(*found);
        }
        if (cs.kind == Value::Name)
            return colorSpace(cs, Value());
        const Value family = doc.resolve(cs.at(0));
        if (family.isName("ICCBased")) {
            const Value stream = doc.resolve(cs.at(1));
            const int n = int(doc.resolved(stream.get("N")).number);
            return n == 4 ? ColorSpace{4, ColorSpace::Cmyk} : n == 3 ? ColorSpace{3, ColorSpace::Rgb} : ColorSpace{1, ColorSpace::Gray};
        }
        if (family.isName("CalRGB") || family.isName("Lab"))
            return {3, ColorSpace::Rgb};
        if (family.isName("CalGray"))
            return {1, ColorSpace::Gray};
        if (family.isName("Pattern"))
            return {1, ColorSpace::Pattern};
        if (family.isName("Indexed"))
            return {1, ColorSpace::Other};
        // Separation, DeviceN: drawn as a tint.
        return {1, ColorSpace::Other};
    }

    void doXObject(const QByteArray &name, const Value &resources, const State &state, int depth) {
        const Value table = doc.resolved(resources.get("XObject"));
        const Value *ref = table.get(name.constData());
        if (!ref)
            return;
        // A form drawn many times is decoded once.
        QByteArray content;
        Value form;
        if (ref->kind == Value::Ref && forms.contains(ref->ref)) {
            form = forms[ref->ref].first;
            content = forms[ref->ref].second;
        } else {
            form = doc.resolve(*ref, &content);
            if (ref->kind == Value::Ref)
                forms.insert(ref->ref, {form, content});
        }
        const Value subtype = doc.resolved(form.get("Subtype"));
        if (subtype.isName("Image")) {
            ++images;
            return;
        }
        if (!subtype.isName("Form"))
            return;
        State inner = state;
        const Value m = doc.resolved(form.get("Matrix"));
        if (m.size() == 6)
            inner.ctm = QTransform(doc.resolve(m.at(0)).number, doc.resolve(m.at(1)).number, doc.resolve(m.at(2)).number,
                                   doc.resolve(m.at(3)).number, doc.resolve(m.at(4)).number, doc.resolve(m.at(5)).number)
                        * state.ctm;
        const Value own = doc.resolved(form.get("Resources"));
        QString group;
        if (const Value *oc = form.get("OC"))
            group = groupOf(*oc, Value());
        marks.append(group);
        run(content, own.kind == Value::DictKind ? own : resources, inner, depth + 1);
        marks.removeLast();
    }

    Document &doc;
    QList<Found> *out;
    QList<QString> marks;
    QHash<int, QPair<Value, QByteArray>> forms;
};

// A color's name for a layer of its own: a plain word when it is one, and its code.
QString colorName(QRgb c) {
    const QColor q(c);
    const int r = q.red(), g = q.green(), b = q.blue();
    QString word;
    const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
    if (hi - lo < 24)
        word = hi < 40 ? QStringLiteral("Black") : hi > 225 ? QStringLiteral("White") : QStringLiteral("Grey");
    else {
        const int h = q.hslHue();
        static const char *names[] = {"Red", "Orange", "Yellow", "Green", "Green", "Green", "Cyan", "Blue", "Blue", "Purple", "Magenta", "Pink"};
        word = QString::fromLatin1(names[((h + 15) / 30) % 12]);
    }
    return word + QStringLiteral(" ") + q.name().toUpper();
}

} // namespace

bool Cad::readPdf(const QByteArray &data, CadDrawing *out, QString *error, int pageIndex) {
    Document doc(data);
    if (!doc.open()) {
        if (error)
            *error = doc.error;
        return false;
    }
    const QList<Document::Page> pages = doc.pages();
    if (pages.isEmpty()) {
        if (error)
            *error = QStringLiteral("no pages found");
        return false;
    }
    doc.readGroups();
    const Document::Page &page = pages.value(std::clamp(pageIndex, 0, int(pages.size()) - 1));

    // Its content: one stream or several, one after another.
    QByteArray content;
    const Value contents = page.dict.get("Contents") ? *page.dict.get("Contents") : Value();
    const Value list = doc.resolve(contents);
    if (list.kind == Value::Array) {
        for (qsizetype i = 0; i < list.size(); ++i)
            content += doc.streamOf(list.at(i)) + '\n';
    } else
        content = doc.streamOf(contents);

    // Page points, from its box's corner, turned as it is shown.
    State state;
    QTransform view = QTransform::fromTranslate(-page.box.left(), -page.box.top());
    if (page.rotate == 90)
        view = view * QTransform(0, -1, 1, 0, 0, page.box.width());
    else if (page.rotate == 180)
        view = view * QTransform(-1, 0, 0, -1, page.box.width(), page.box.height());
    else if (page.rotate == 270)
        view = view * QTransform(0, 1, -1, 0, page.box.height(), 0);
    state.ctm = view;

    QList<Found> found;
    Painter painter(doc, &found);
    painter.run(content, page.resources, state, 0);

    // By its own layers when it has them, else by color.
    bool grouped = false;
    for (const Found &f : std::as_const(found))
        grouped = grouped || !f.group.isEmpty();
    CadDrawing d;
    QHash<QString, int> layerOf;
    QHash<QString, int> groupNumber;
    for (auto it = doc.groupNames.cbegin(); it != doc.groupNames.cend(); ++it)
        groupNumber.insert(it.value(), it.key());
    CadDrawing::Block model;
    const QRectF paper(0, 0, page.rotate % 180 ? page.box.height() : page.box.width(),
                       page.rotate % 180 ? page.box.width() : page.box.height());
    int dropped = 0;
    for (Found &f : found) {
        const QRectF b = f.points.boundingRect();
        // A fill as big as the sheet is its background.
        if (f.closed && b.width() * b.height() > 0.8 * paper.width() * paper.height()) {
            ++dropped;
            continue;
        }
        const QString name = grouped ? (f.group.isEmpty() ? QStringLiteral("0") : f.group) : colorName(f.color);
        int layer = layerOf.value(name, -1);
        if (layer < 0) {
            layer = int(d.layers.size());
            layerOf.insert(name, layer);
            CadDrawing::Layer l;
            l.name = name;
            l.color = f.color | 0xff000000;
            l.off = grouped && doc.groupsOff.contains(groupNumber.value(name, -1));
            d.layers.append(l);
        }
        CadDrawing::Path p;
        p.points = std::move(f.points);
        p.closed = f.closed;
        p.dashed = f.dashed;
        p.layer = layer;
        p.linetype = p.dashed ? CadDrawing::Dashed : CadDrawing::Continuous;
        if (grouped && (f.color | 0xff000000) != d.layers[layer].color)
            p.color = f.color | 0xff000000;
        model.paths.append(std::move(p));
    }
    if (model.paths.isEmpty()) {
        if (error)
            *error = painter.images > 0 ? QStringLiteral("scanned") : QStringLiteral("nothing drawn");
        return false;
    }
    // The biggest layers first: what the plan is mostly drawn in.
    if (!grouped) {
        QList<int> counts(d.layers.size(), 0);
        for (const CadDrawing::Path &p : std::as_const(model.paths))
            ++counts[p.layer];
        QList<int> order(d.layers.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return counts[a] > counts[b]; });
        QList<int> where(order.size());
        QList<CadDrawing::Layer> sorted;
        for (qsizetype i = 0; i < order.size(); ++i) {
            where[order[i]] = int(i);
            sorted.append(d.layers[order[i]]);
        }
        d.layers = sorted;
        for (CadDrawing::Path &p : model.paths)
            p.layer = where[p.layer];
    }
    d.blocks.append(model);
    d.paperMm = 25.4 / 72;
    QStringList skipped;
    if (painter.texts > 0)
        skipped << QStringLiteral("text %1").arg(painter.texts);
    if (painter.images > 0)
        skipped << QStringLiteral("images %1").arg(painter.images);
    if (painter.shadings > 0)
        skipped << QStringLiteral("shadings %1").arg(painter.shadings);
    if (pages.size() > 1)
        skipped << QStringLiteral("pages %1").arg(pages.size() - 1);
    d.skipped = skipped.join(QStringLiteral(", "));
    d.flatten();
    *out = std::move(d);
    return true;
}
