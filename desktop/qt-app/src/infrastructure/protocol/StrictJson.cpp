// StrictJson.cpp — 严格 JSON 解析器实现（设计说明见头文件）。
#include "infrastructure/protocol/StrictJson.h"

#include <QStringDecoder>
#include <QStringView>

#include <limits>

namespace sio {
namespace json {

// ---------------------------------------------------------------- Value

Value Value::makeBool(bool b)
{
    Value v;
    v.m_data->type = Type::Bool;
    v.m_data->b = b;
    return v;
}
Value Value::makeInt(qint64 i)
{
    Value v;
    v.m_data->type = Type::Int;
    v.m_data->i = i;
    return v;
}
Value Value::makeDouble(double d)
{
    Value v;
    v.m_data->type = Type::Double;
    v.m_data->d = d;
    return v;
}
Value Value::makeString(QString s)
{
    Value v;
    v.m_data->type = Type::String;
    v.m_data->s = std::move(s);
    return v;
}
Value Value::makeArray()
{
    Value v;
    v.m_data->type = Type::Array;
    return v;
}
Value Value::makeObject()
{
    Value v;
    v.m_data->type = Type::Object;
    return v;
}

const Value& Value::nullValue()
{
    static const Value kNull;
    return kNull;
}

const Value& Value::at(qsizetype i) const
{
    if (type() != Type::Array || i < 0 || i >= m_data->arr.size())
        return nullValue();
    return m_data->arr.at(i);
}

const Value* Value::find(const QString& k) const
{
    if (type() != Type::Object)
        return nullptr;
    for (const auto& [key, val] : m_data->obj) {
        if (key == k)
            return &val;
    }
    return nullptr;
}

const Value& Value::key(const QString& k) const
{
    const Value* v = find(k);
    return v ? *v : nullValue();
}

QList<QString> Value::objectKeys() const
{
    QList<QString> out;
    if (type() == Type::Object) {
        for (const auto& [key, val] : m_data->obj)
            out.append(key);
    }
    return out;
}

void Value::set(const QString& k, Value v)
{
    Q_ASSERT(type() == Type::Object);
    for (auto& [key, val] : m_data->obj) {
        if (key == k) {
            val = std::move(v); // 重复键：后者覆盖
            return;
        }
    }
    m_data->obj.emplace_back(k, std::move(v));
}

void Value::append(Value v)
{
    Q_ASSERT(type() == Type::Array);
    m_data->arr.append(std::move(v));
}

// ---------------------------------------------------------------- Parser

namespace {

class Parser {
public:
    Parser(QStringView text, int maxDepth)
        : m_text(text), m_maxDepth(maxDepth)
    {}

    std::optional<Value> run(QString* error, qsizetype* errorOffset)
    {
        skipWs();
        Value root;
        if (!parseValue(root, 1, error, errorOffset))
            return std::nullopt;
        skipWs();
        if (m_pos != m_text.size()) {
            fail(error, errorOffset, QStringLiteral("顶层值之后存在多余内容"));
            return std::nullopt;
        }
        return root;
    }

private:
    QStringView m_text;
    qsizetype m_pos = 0;
    int m_maxDepth;

    void fail(QString* error, qsizetype* offset, const QString& msg) const
    {
        if (error)
            *error = msg;
        if (offset)
            *offset = m_pos;
    }

    bool eof() const { return m_pos >= m_text.size(); }
    QChar peek() const { return m_text.at(m_pos); }
    bool consume(QChar c)
    {
        if (!eof() && peek() == c) {
            ++m_pos;
            return true;
        }
        return false;
    }
    void skipWs()
    {
        while (!eof()) {
            const char16_t c = peek().unicode();
            if (c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0D)
                ++m_pos;
            else
                break;
        }
    }

    bool literal(const char16_t* word, qsizetype len)
    {
        if (m_pos + len > m_text.size())
            return false;
        for (qsizetype i = 0; i < len; ++i) {
            if (m_text.at(m_pos + i).unicode() != word[i])
                return false;
        }
        m_pos += len;
        return true;
    }

    bool parseValue(Value& out, int depth, QString* error, qsizetype* offset)
    {
        if (depth > m_maxDepth) {
            fail(error, offset, QStringLiteral("嵌套深度超过上限 %1").arg(m_maxDepth));
            return false;
        }
        if (eof()) {
            fail(error, offset, QStringLiteral("输入在期待值处结束"));
            return false;
        }
        switch (peek().unicode()) {
        case u'{':
            return parseObject(out, depth, error, offset);
        case u'[':
            return parseArray(out, depth, error, offset);
        case u'"': {
            QString s;
            if (!parseString(s, error, offset))
                return false;
            out = Value::makeString(std::move(s));
            return true;
        }
        case u't':
            if (literal(u"true", 4)) {
                out = Value::makeBool(true);
                return true;
            }
            fail(error, offset, QStringLiteral("非法字面量（期待 true）"));
            return false;
        case u'f':
            if (literal(u"false", 5)) {
                out = Value::makeBool(false);
                return true;
            }
            fail(error, offset, QStringLiteral("非法字面量（期待 false）"));
            return false;
        case u'n':
            if (literal(u"null", 4)) {
                out = Value::makeNull();
                return true;
            }
            // NaN/Infinity 等标识符在此被作为非法字面量拒绝。
            fail(error, offset, QStringLiteral("非法字面量（期待 null；NaN/Infinity 非法）"));
            return false;
        default:
            if (peek() == u'-' || (peek().unicode() >= u'0' && peek().unicode() <= u'9'))
                return parseNumber(out, error, offset);
            fail(error, offset, QStringLiteral("非法起始字符 U+%1")
                                     .arg(QString::number(peek().unicode(), 16)));
            return false;
        }
    }

    bool parseObject(Value& out, int depth, QString* error, qsizetype* offset)
    {
        Q_ASSERT(peek() == u'{');
        ++m_pos;
        out = Value::makeObject();
        skipWs();
        if (consume(u'}'))
            return true;
        while (true) {
            skipWs();
            if (eof() || peek() != u'"') {
                fail(error, offset, QStringLiteral("对象键必须是字符串"));
                return false;
            }
            QString k;
            if (!parseString(k, error, offset))
                return false;
            skipWs();
            if (!consume(u':')) {
                fail(error, offset, QStringLiteral("对象键后缺少 ':'"));
                return false;
            }
            skipWs();
            Value v;
            if (!parseValue(v, depth + 1, error, offset))
                return false;
            out.set(k, std::move(v));
            skipWs();
            if (consume(u','))
                continue;
            if (consume(u'}'))
                return true;
            fail(error, offset, QStringLiteral("对象成员后缺少 ',' 或 '}'"));
            return false;
        }
    }

    bool parseArray(Value& out, int depth, QString* error, qsizetype* offset)
    {
        Q_ASSERT(peek() == u'[');
        ++m_pos;
        out = Value::makeArray();
        skipWs();
        if (consume(u']'))
            return true;
        while (true) {
            skipWs();
            Value v;
            if (!parseValue(v, depth + 1, error, offset))
                return false;
            out.append(std::move(v));
            skipWs();
            if (consume(u','))
                continue;
            if (consume(u']'))
                return true;
            fail(error, offset, QStringLiteral("数组元素后缺少 ',' 或 ']'"));
            return false;
        }
    }

    bool parseString(QString& out, QString* error, qsizetype* offset)
    {
        Q_ASSERT(peek() == u'"');
        ++m_pos; // 跳过开引号
        QString s;
        while (true) {
            if (eof()) {
                fail(error, offset, QStringLiteral("字符串未闭合"));
                return false;
            }
            const char16_t c = peek().unicode();
            if (c == u'"') {
                ++m_pos;
                out = std::move(s);
                return true;
            }
            if (c < 0x20) {
                fail(error, offset, QStringLiteral("字符串含未转义控制字符 U+%1")
                                         .arg(QString::number(c, 16)));
                return false;
            }
            if (c != u'\\') {
                s.append(QChar(c));
                ++m_pos;
                continue;
            }
            // 转义序列
            ++m_pos;
            if (eof()) {
                fail(error, offset, QStringLiteral("转义序列不完整"));
                return false;
            }
            const char16_t e = peek().unicode();
            ++m_pos;
            switch (e) {
            case u'"': s.append(u'"'); break;
            case u'\\': s.append(u'\\'); break;
            case u'/': s.append(u'/'); break;
            case u'b': s.append(u'\b'); break;
            case u'f': s.append(u'\f'); break;
            case u'n': s.append(u'\n'); break;
            case u'r': s.append(u'\r'); break;
            case u't': s.append(u'\t'); break;
            case u'u': {
                quint32 cp = 0;
                if (!readHex4(cp, error, offset))
                    return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // 高代理：必须紧跟 \uDC00-\uDFFF
                    if (!(m_pos + 1 < m_text.size() && m_text.at(m_pos) == u'\\'
                          && m_text.at(m_pos + 1) == u'u')) {
                        fail(error, offset, QStringLiteral("孤立的高代理 \\u%1")
                                                 .arg(QString::number(cp, 16)));
                        return false;
                    }
                    m_pos += 2;
                    quint32 lo = 0;
                    if (!readHex4(lo, error, offset))
                        return false;
                    if (lo < 0xDC00 || lo > 0xDFFF) {
                        fail(error, offset, QStringLiteral("\\u 代理对不配对"));
                        return false;
                    }
                    const quint32 full = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    // 编码为 UTF-16 代理对
                    s.append(QChar(static_cast<char16_t>(0xD800 + ((full - 0x10000) >> 10))));
                    s.append(QChar(static_cast<char16_t>(0xDC00 + ((full - 0x10000) & 0x3FF))));
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    fail(error, offset, QStringLiteral("孤立的低代理 \\u%1")
                                             .arg(QString::number(cp, 16)));
                    return false;
                } else {
                    s.append(QChar(static_cast<char16_t>(cp)));
                }
                break;
            }
            default:
                fail(error, offset, QStringLiteral("非法转义字符 '\\%1'").arg(QChar(e)));
                return false;
            }
        }
    }

    bool readHex4(quint32& out, QString* error, qsizetype* offset)
    {
        out = 0;
        for (int i = 0; i < 4; ++i) {
            if (eof()) {
                fail(error, offset, QStringLiteral("\\u 转义不完整"));
                return false;
            }
            const char16_t c = peek().unicode();
            quint32 d;
            if (c >= u'0' && c <= u'9')
                d = static_cast<quint32>(c - u'0');
            else if (c >= u'a' && c <= u'f')
                d = static_cast<quint32>(c - u'a' + 10);
            else if (c >= u'A' && c <= u'F')
                d = static_cast<quint32>(c - u'A' + 10);
            else {
                fail(error, offset, QStringLiteral("\\u 后须为 4 位十六进制"));
                return false;
            }
            out = (out << 4) | d;
            ++m_pos;
        }
        return true;
    }

    bool parseNumber(Value& out, QString* error, qsizetype* offset)
    {
        const qsizetype start = m_pos;
        bool negative = false;
        if (consume(u'-')) {
            negative = true;
            if (eof() || peek() < u'0' || peek() > u'9') {
                fail(error, offset, QStringLiteral("'-' 后必须是数字"));
                return false;
            }
        }
        // 整数部分：0 或 [1-9][0-9]*（前导零非法）
        if (consume(u'0')) {
            // 0 之后不得再跟数字
            if (!eof() && peek() >= u'0' && peek() <= u'9') {
                fail(error, offset, QStringLiteral("数字前导零非法"));
                return false;
            }
        } else {
            while (!eof() && peek() >= u'0' && peek() <= u'9')
                ++m_pos;
            if (m_pos == start + (negative ? 1 : 0)) {
                fail(error, offset, QStringLiteral("数字格式非法"));
                return false;
            }
        }
        bool isIntegerLiteral = true;
        if (consume(u'.')) {
            isIntegerLiteral = false;
            if (eof() || peek() < u'0' || peek() > u'9') {
                fail(error, offset, QStringLiteral("小数点后必须有数字"));
                return false;
            }
            while (!eof() && peek() >= u'0' && peek() <= u'9')
                ++m_pos;
        }
        if (!eof() && (peek() == u'e' || peek() == u'E')) {
            isIntegerLiteral = false;
            ++m_pos;
            if (!eof() && (peek() == u'+' || peek() == u'-'))
                ++m_pos;
            if (eof() || peek() < u'0' || peek() > u'9') {
                fail(error, offset, QStringLiteral("指数后必须有数字"));
                return false;
            }
            while (!eof() && peek() >= u'0' && peek() <= u'9')
                ++m_pos;
        }

        const QStringView token = m_text.mid(start, m_pos - start);
        if (isIntegerLiteral) {
            // 整数字面量：qlonglong 累加 + 溢出检测
            constexpr qint64 kMax = std::numeric_limits<qint64>::max();
            qint64 acc = 0;
            for (QChar c : token) {
                if (c == u'-')
                    continue;
                const int d = c.unicode() - u'0';
                if (acc > (kMax - d) / 10) {
                    fail(error, offset, QStringLiteral("整数字面量超出 int64 范围"));
                    return false;
                }
                acc = acc * 10 + d;
            }
            out = Value::makeInt(negative ? -acc : acc);
            return true;
        }
        bool okConv = false;
        const double d = token.toDouble(&okConv);
        if (!okConv || !qIsFinite(d)) {
            fail(error, offset, QStringLiteral("浮点字面量非法或非有限值"));
            return false;
        }
        out = Value::makeDouble(d);
        return true;
    }
};

} // namespace

ParseResult parse(const QByteArray& utf8, const ParseOptions& opts)
{
    ParseResult r;
    if (utf8.size() > opts.maxBytes) {
        r.error = QStringLiteral("输入超过 %1 字节上限").arg(opts.maxBytes);
        return r;
    }
    // 严格 UTF-8 解码：非法序列 → 错误（接收方按 UTF-8 解码，非法即整条失败）。
    QStringDecoder dec(QStringConverter::Utf8);
    const QString text = dec(utf8);
    if (dec.hasError()) {
        r.error = QStringLiteral("输入不是合法 UTF-8");
        return r;
    }
    // QStringDecoder 会透明剥掉 UTF-8 BOM；协议语义下 BOM 是非法起始字符
    // （TV-PAYLOAD-031），须在字节层显式拒绝。
    if (utf8.size() >= 3 && static_cast<unsigned char>(utf8[0]) == 0xEF
        && static_cast<unsigned char>(utf8[1]) == 0xBB
        && static_cast<unsigned char>(utf8[2]) == 0xBF) {
        r.error = QStringLiteral("输入以 BOM 开头（JSON 不允许 BOM）");
        return r;
    }
    Parser p(text, opts.maxDepth);
    std::optional<Value> v = p.run(&r.error, &r.offset);
    if (!v)
        return r;
    r.value = std::move(*v);
    r.ok = true;
    return r;
}

} // namespace json
} // namespace sio
