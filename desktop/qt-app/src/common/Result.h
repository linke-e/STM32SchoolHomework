// Result.h — Repository/服务层同步返回值封装（头文件状态：[PENDING] → Agent 00 批准）。
//
// 设计约束：
//   - 错误必须携带 AppError（INTERFACE_CONTRACTS「错误语义」），不得以裸 bool 表达失败。
//   - Result 本身仅用于同线程同步调用（Repository 查询、配置加载等）；
//     跨线程通知一律走 MqttService 的值语义信号。
//   - Result<void> 通过空结构体 ErrVoid 特化支持。
#ifndef SIO_COMMON_RESULT_H
#define SIO_COMMON_RESULT_H

#include "common/AppError.h"

namespace sio {

struct ErrVoid {
};

template <typename T>
class Result {
public:
    // 工厂：ok()/fail()；谓词：isOk()（避免与 Result<void> 的无参工厂同名冲突）。
    static Result ok(T value)
    {
        Result r;
        r.m_value = std::move(value);
        return r;
    }
    static Result fail(AppError error)
    {
        Result r;
        r.m_error = std::move(error);
        return r;
    }

    bool isOk() const { return m_error.isNull(); }
    explicit operator bool() const { return isOk(); }

    // 仅在 isOk() 为真时访问（调试构建下断言）。
    const T& value() const
    {
        Q_ASSERT_X(isOk(), "Result::value", "accessing value of a failed Result");
        return m_value;
    }
    T& value()
    {
        Q_ASSERT_X(isOk(), "Result::value", "accessing value of a failed Result");
        return m_value;
    }
    T takeValue() { return std::move(value()); }

    const AppError& error() const
    {
        Q_ASSERT_X(!isOk(), "Result::error", "accessing error of a successful Result");
        return m_error;
    }

private:
    Result() = default;
    T m_value{};
    AppError m_error;
};

template <>
class Result<void> {
public:
    static Result ok() { return Result(); }
    static Result fail(AppError error)
    {
        Result r;
        r.m_error = std::move(error);
        return r;
    }

    bool isOk() const { return m_error.isNull(); }
    explicit operator bool() const { return isOk(); }

    const AppError& error() const
    {
        Q_ASSERT_X(!isOk(), "Result::error", "accessing error of a successful Result");
        return m_error;
    }

private:
    Result() = default;
    ErrVoid m_value{};
    AppError m_error;
};

} // namespace sio

#endif // SIO_COMMON_RESULT_H
