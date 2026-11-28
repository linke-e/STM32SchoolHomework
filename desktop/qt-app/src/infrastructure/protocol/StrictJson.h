// StrictJson.h — 面向协议校验的严格 JSON 解析器。
//
// 为什么不用 QJsonDocument：Qt 的 JSON 解析把所有数字存为 double，"1" 与 "1.0"
// 无法区分，且超过 2^53 的整数（如远期 timestamp_utc_ms）会静默丢精度。
// DATA_SCHEMA §4 要求整数型字段必须为 JSON 整数字面量（"1.0"/"1e3"/true/"1" 一律
// 视为类型错误），因此解析器必须保留整型/浮型的原始区分。
//
// 特性（均为有界实现，AGENTS.md「工程质量」）：
//   - 严格 RFC 8259 语法：拒绝 NaN/Infinity 字面量、注释、单引号、尾随内容、
//     BOM（作为非空白字符拒绝）、重复键按"后者覆盖"（协议规定接收方行为不作规定）。
//   - 数字分类：无小数点/指数的 token → Int（qlonglong，溢出即报错）；
//     其余 → Double（必须有限）。
//   - 字符串转义完整支持（\uXXXX 含代理对），拒绝孤立代理与原始控制字符。
//   - 输入必须为合法 UTF-8（QStringDecoder 校验）；深度与字节数有上限。
#ifndef SIO_INFRA_PROTOCOL_STRICTJSON_H
#define SIO_INFRA_PROTOCOL_STRICTJSON_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <memory>
#include <utility>

namespace sio {
namespace json {

class Value {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    Value() : m_data(std::make_shared<Data>()) {} // Null
    static Value makeNull() { return Value(); }
    static Value makeBool(bool b);
    static Value makeInt(qint64 v);
    static Value makeDouble(double v);
    static Value makeString(QString s);
    static Value makeArray();
    static Value makeObject();

    Type type() const { return m_data->type; }
    bool isNull() const { return type() == Type::Null; }
    bool isBool() const { return type() == Type::Bool; }
    bool isInt() const { return type() == Type::Int; }
    bool isDouble() const { return type() == Type::Double; }
    bool isNumber() const { return isInt() || isDouble(); }
    bool isString() const { return type() == Type::String; }
    bool isArray() const { return type() == Type::Array; }
    bool isObject() const { return type() == Type::Object; }

    bool toBool() const { return isBool() && m_data->b; }
    qint64 toInt() const { return isInt() ? m_data->i : 0; }
    double toDouble() const
    {
        return isInt() ? static_cast<double>(m_data->i) : (isDouble() ? m_data->d : 0.0);
    }
    const QString& toString() const
    {
        static const QString kEmpty;
        return isString() ? m_data->s : kEmpty;
    }

    qsizetype size() const
    {
        return type() == Type::Array ? m_data->arr.size()
                                     : (type() == Type::Object ? m_data->obj.size() : 0);
    }
    // 数组取值：越界返回 nullValue()（调用方以 isNull() 判定）。
    const Value& at(qsizetype i) const;
    // 对象查找：缺失返回 nullValue()。
    const Value& key(const QString& k) const;
    const Value* find(const QString& k) const;
    // 对象键（按插入序）。
    QList<QString> objectKeys() const;
    void set(const QString& k, Value v); // 仅构建期使用；重复键覆盖
    void append(Value v);                // 仅构建期使用

    static const Value& nullValue();

private:
    struct Data {
        Type type = Type::Null;
        bool b = false;
        qint64 i = 0;
        double d = 0.0;
        QString s;
        QList<Value> arr;
        QList<std::pair<QString, Value>> obj;
    };
    std::shared_ptr<Data> m_data; // 隐式共享（值语义、可安全跨线程拷贝）
};

struct ParseOptions {
    int maxDepth = 16;             // 嵌套深度上限（根为 1）
    qint64 maxBytes = 256 * 1024;  // 输入字节数上限（有界解析）
};

struct ParseResult {
    Value value;
    bool ok = false;
    QString error;    // 人类可读错误（含上下文）
    qsizetype offset = -1; // 字符偏移（QString 内），供诊断
};

// 解析 UTF-8 字节流。非法 UTF-8 / 超限 / 语法错误 → ok=false。
ParseResult parse(const QByteArray& utf8, const ParseOptions& opts = ParseOptions());

} // namespace json
} // namespace sio

#endif // SIO_INFRA_PROTOCOL_STRICTJSON_H
