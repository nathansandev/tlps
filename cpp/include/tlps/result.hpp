#ifndef TLPS_RESULT_HPP
#define TLPS_RESULT_HPP

#include <stdexcept>
#include <cstddef>
#include <utility>
#include <variant>

namespace tlps
{

template <typename T, typename E> class Result
{
public:
    static Result Success(T value)
    {
        return Result(std::in_place_index<0>, std::move(value));
    }

    static Result Failure(E error)
    {
        return Result(std::in_place_index<1>, std::move(error));
    }

    bool HasValue() const noexcept
    {
        return m_value.index() == 0;
    }

    explicit operator bool() const noexcept
    {
        return HasValue();
    }

    T& Value()
    {
        if (!HasValue())
        {
            throw std::logic_error("result has no value");
        }
        return std::get<0>(m_value);
    }

    const T& Value() const
    {
        if (!HasValue())
        {
            throw std::logic_error("result has no value");
        }
        return std::get<0>(m_value);
    }

    E& Error()
    {
        if (HasValue())
        {
            throw std::logic_error("result has no error");
        }
        return std::get<1>(m_value);
    }

    const E& Error() const
    {
        if (HasValue())
        {
            throw std::logic_error("result has no error");
        }
        return std::get<1>(m_value);
    }

private:
    template <typename... Args>
    explicit Result(std::in_place_index_t<0> index, Args&&... args) : m_value(index, std::forward<Args>(args)...)
    {
    }

    template <typename... Args>
    explicit Result(std::in_place_index_t<1> index, Args&&... args) : m_value(index, std::forward<Args>(args)...)
    {
    }

    std::variant<T, E> m_value;
};

template <typename E> class Result<void, E>
{
public:
    static Result Success()
    {
        return Result(true, E{});
    }

    static Result Success(std::nullptr_t)
    {
        return Result(true, E{});
    }

    static Result Failure(E error)
    {
        return Result(false, std::move(error));
    }

    bool HasValue() const noexcept
    {
        return m_hasValue;
    }

    explicit operator bool() const noexcept
    {
        return HasValue();
    }

    const E& Error() const
    {
        if (m_hasValue)
            throw std::logic_error("result has no error");
        return m_error;
    }

private:
    Result(bool hasValue, E error) : m_hasValue(hasValue), m_error(std::move(error))
    {
    }

    bool m_hasValue;
    E m_error;
};

} // namespace tlps

#endif
