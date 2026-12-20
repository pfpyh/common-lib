/**********************************************************************
MIT License

Copyright (c) 2025 Park Younghwan

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
**********************************************************************/

#pragma once

#include "common/CommonHeader.hpp"

#include <functional>
#include <stdint.h>
#include <cmath>

#define MATH_EXCEPTION_ENABLE

#if defined(MATH_EXCEPTION_ENABLE)
#include <iostream>
#include <string>
#include <stdexcept>
#endif

namespace common::math
{
template <typename T>
class Matrix;

namespace util
{
template <typename T>
auto eye(const int32_t row, const int32_t col) -> Matrix<T>;

template <typename T>
auto eye(const int32_t size) -> Matrix<T>;

template <typename T>
auto minor(const Matrix<T>& minor_mat, int32_t mat_size, Matrix<T>& new_minor_mat) -> void;

template <typename T>
auto determine(const Matrix<T>& minor_mat, int32_t size) -> T;

template <typename T>
auto cofactor(const Matrix<T>& minor_mat) -> Matrix<T>;

template <typename T>
auto inverse(const Matrix<T>& mat) -> Matrix<T>;
} // namespace util

template <typename T>
class Matrix
{
private :
    T** _mat = nullptr;

public :
    const int32_t _row;
    const int32_t _col;

public :
    Matrix(const int32_t row, const int32_t col)
        : _row(row), _col(col)
    {
        _mat = new T * [_row];
        for (int32_t x = 0; x < _row; ++x)
            _mat[x] = new T[_col];
    }

    Matrix(const int32_t size)
        : Matrix(size, size) {}

    Matrix(const int32_t size, const T mat[][4])
        : _row(size), _col(size)
    {
        if (size > 4)
            throw std::out_of_range("Matrix array source has only 4 columns.");
        _mat = new T * [_row]();
        for (int32_t row = 0; row < _row; ++row)
            _mat[row] = new T[_col];
        for (int32_t row = 0; row < _row; ++row)
            for (int32_t col = 0; col < _col; ++col)
                _mat[row][col] = mat[row][col];
    }

    Matrix(const Matrix& mat)
        : _row(mat._row), _col(mat._col)
    {
        _mat = new T * [_row];
        for (int32_t row = 0; row < _row; ++row)
        {
            _mat[row] = new T[_col];
            for (int32_t col = 0; col < _col; ++col)
                _mat[row][col] = mat[row][col];
        };
    }

    Matrix(Matrix&& mat) noexcept
        : _mat(mat._mat), _row(mat._row), _col(mat._col)
    {
        mat._mat = nullptr;
    }

    ~Matrix()
    {
        if (_mat != nullptr)
        {
            for (int32_t row = 0; row < _row; ++row)
                delete[] _mat[row];
            delete[] _mat;
        }
    }

public :
    T* operator[](const int32_t row) { return _mat[row]; };
    const T* operator[](const int32_t row) const { return _mat[row]; };
    Matrix& operator=(const Matrix& mat)
    {
        if (_col != mat._col || _row != mat._row)
            throw std::out_of_range("Matrix size not matched.");

        if (this != &mat)
        {
            if (_mat == nullptr)
            {
                // Moved-from destination: build replacement storage first
                // and publish it only once every row is allocated, so a
                // failed allocation leaves _mat null and retryable.
                T** restored = new T * [_row]();
                try
                {
                    for (int32_t row = 0; row < _row; ++row)
                        restored[row] = new T[_col];
                }
                catch (...)
                {
                    for (int32_t row = 0; row < _row; ++row)
                        delete[] restored[row];
                    delete[] restored;
                    throw;
                }
                _mat = restored;
            }
            traversal([this, &mat](const int32_t row, const int32_t col) {
                _mat[row][col] = mat[row][col];
            });
        }
        return *this;
    };

    auto print() -> void
    {
        std::string output;
        for (int32_t row = 0; row < _row; ++row)
        {
            for (int32_t col = 0; col < _col; ++col)
            {
                output += std::to_string(_mat[row][col]) + "\t";
            }
            output += "\n";
        }
        std::cout << output;
    }

    auto traversal(std::function<void(const int32_t row, const int32_t col)> func) -> void
    {
        for (int32_t __row = 0; __row < _row; ++__row)
            for (int32_t __col = 0; __col < _col; ++__col)
                func(__row, __col);
    }

    auto traversal(std::function<void(const int32_t row, const int32_t col)> func) const -> void
    {
        for (int32_t __row = 0; __row < _row; ++__row)
            for (int32_t __col = 0; __col < _col; ++__col)
                func(__row, __col);
    }

    auto traversal(std::function<void(const int32_t row, const int32_t col, const T& value)> func) -> void
    {
        for (int32_t __row = 0; __row < _row; ++__row)
            for (int32_t __col = 0; __col < _col; ++__col)
                func(__row, __col, _mat[__row][__col]);
    }

    auto traversal(std::function<void(const int32_t row, const int32_t col, const T& value)> func) const -> void
    {
        for (int32_t __row = 0; __row < _row; ++__row)
            for (int32_t __col = 0; __col < _col; ++__col)
                func(__row, __col, _mat[__row][__col]);
    }

    auto transpose() const -> Matrix
    {
        Matrix<T> rtn(_col, _row);
        traversal([&rtn](const int32_t row, const int32_t col, const T& value) {
            rtn[col][row] = value;
        });
        return rtn;
    }

    auto inverse() const -> Matrix
    {
        return util::inverse((*this));
    }
};

template <typename T>
Matrix<T> operator+(const Matrix<T>& lhs, const Matrix<T>& rhs);

template <typename T>
Matrix<T> operator-(const Matrix<T>& lhs, const Matrix<T>& rhs);

template <typename T>
Matrix<T> operator*(const Matrix<T>& lhs, const Matrix<T>& rhs);

template <typename T>
Matrix<T> operator*(const Matrix<T>& lhs, const T& scalar);

template <typename T>
Matrix<T> operator*(const T& scalar, const Matrix<T>& rhs);

// Matrix/matrix division is ambiguous (left vs right division), so it is
// intentionally not provided. Use lhs * rhs.inverse() explicitly.
template <typename T>
Matrix<T> operator/(const Matrix<T>& lhs, const Matrix<T>& rhs) = delete;

template <typename T>
Matrix<T> operator/(const Matrix<T>& lhs, const T& scalar);

template <typename T>
Matrix<T> operator+(const Matrix<T>& lhs, const Matrix<T>& rhs)
{
#if defined(MATH_EXCEPTION_ENABLE)
    if (lhs._row != rhs._row || lhs._col != rhs._col)
        throw std::out_of_range("Size not matched.");
#endif
    Matrix<T> rtn(lhs._row, lhs._col);
    rtn.traversal([&rtn, &lhs, &rhs](const int32_t row, const int32_t col) -> void {
        rtn[row][col] = lhs[row][col] + rhs[row][col];
    });
    return rtn;
};

template <typename T>
Matrix<T> operator-(const Matrix<T>& lhs, const Matrix<T>& rhs)
{
#if defined(MATH_EXCEPTION_ENABLE)
    if (lhs._row != rhs._row || lhs._col != rhs._col)
        throw std::out_of_range("Size not matched.");
#endif
    Matrix<T> rtn(lhs._row, lhs._col);
    rtn.traversal([&rtn, &lhs, &rhs](const int32_t row, const int32_t col)
    {
        rtn[row][col] = lhs[row][col] - rhs[row][col];
    });
    return rtn;
};

template <typename T>
Matrix<T> operator*(const Matrix<T>& lhs, const Matrix<T>& rhs)
{
#if defined(MATH_EXCEPTION_ENABLE)
    if (lhs._col != rhs._row)
        throw std::out_of_range("Size not matched.");
#endif

    Matrix<T> rtn(lhs._row, rhs._col);
    for (int32_t row = 0; row < lhs._row; ++row)
    {
        for (int32_t col = 0; col < rhs._col; ++col)
        {
            T sum = lhs[row][0] * rhs[0][col];
            for (int32_t x = 1; x < lhs._col; ++x)
            {
                sum += lhs[row][x] * rhs[x][col];
            }
            rtn[row][col] = sum;
        }
        
    }
    return rtn;
};

template <typename T>
Matrix<T> operator*(const Matrix<T>& lhs, const T& scalar)
{
    Matrix<T> rtn(lhs);
    lhs.traversal([&rtn, &scalar](const int32_t row, const int32_t col, const T& value) {
        rtn[row][col] = value * scalar;
    });
    return rtn;
};

template <typename T>
Matrix<T> operator*(const T& scalar, const Matrix<T>& rhs)
{
    Matrix<T> rtn(rhs);
    rhs.traversal([&rtn, &scalar](const int32_t row, const int32_t col, const T& value) {
        rtn[row][col] = value * scalar;
    });
    return rtn;
}

template <typename T>
Matrix<T> operator/(const Matrix<T>& lhs, const T& scalar)
{
    Matrix<T> rtn(lhs);
    rtn.traversal([&rtn, scalar](const int32_t row, const int32_t col) {
        rtn[row][col] = rtn[row][col] / scalar;
    });
    return rtn;
};

namespace util
{
template <typename T>
auto eye(const int32_t col, const int32_t row) -> Matrix<T>
{
    Matrix<T> rtn(col, row);
    rtn.traversal([&rtn](const int32_t row, const int32_t col) {
        if (row == col) rtn[row][col] = 1;
        else rtn[row][col] = 0;
    });
    return rtn;
};

template <typename T>
auto eye(const int32_t size) -> Matrix<T>
{
    Matrix<T> rtn(size, size);
    rtn.traversal([&rtn](const int32_t row, const int32_t col) {
        if (row == col) rtn[row][col] = 1;
        else rtn[row][col] = 0;
    });
    return rtn;
};

template <typename T>
auto minor(const Matrix<T>& minor_mat, int32_t mat_size, Matrix<T>& new_minor_mat) -> void
{
    int32_t x = 0, y = 0;
    for (int32_t row = 1; row < minor_mat._row; row++)
    {
        for (int32_t col = 0; col < minor_mat._col; col++)
        {
            if (col == mat_size) continue;

            new_minor_mat[x][y] = minor_mat[row][col];
            y++;
            if (y == (minor_mat._col - 1))
            {
                x++;
                y = 0;
            }
        }
    }
};

template <typename T>
auto determine(const Matrix<T>& minor_mat, int32_t size) -> T
{
    T sum = 0;
    Matrix<T> new_minor_mat(minor_mat._col, minor_mat._row);
    if (size == 1)
        return minor_mat[0][0];
    else if (size == 2)
        return (minor_mat[0][0] * minor_mat[1][1] - minor_mat[0][1] * minor_mat[1][0]);
    else {
        for (int32_t col = 0; col < size; col++)
        {
            minor(minor_mat, col, new_minor_mat);	// function
            sum += static_cast<T>((minor_mat[0][col] * std::pow(-1, col) * determine(new_minor_mat, (size - 1))));
        }
    }
    return sum;
};

template <typename T>
auto cofactor(const Matrix<T>& minor_mat) -> Matrix<T>
{
    Matrix<T> new_minor_mat(minor_mat._col, minor_mat._row);
    Matrix<T> cofactor_mat(minor_mat._col, minor_mat._row);

    for (int32_t row3 = 0; row3 < minor_mat._row; row3++)
    {
        for (int32_t col3 = 0; col3 < minor_mat._col; col3++)
        {
            int32_t row2 = 0;
            int32_t col2 = 0;
            for (int32_t row = 0; row < minor_mat._row; row++)
            {
                for (int32_t col = 0; col < minor_mat._col; col++)
                {
                    if (row != row3 && col != col3)
                    {
                        new_minor_mat[row2][col2] = minor_mat[row][col];
                        if (col2 < (minor_mat._col - 2))
                            col2++;
                        else
                        {
                            col2 = 0;
                            row2++;
                        }
                    }
                }
            }
            cofactor_mat[row3][col3] = pow(-1, (row3 + col3)) * determine(new_minor_mat, (minor_mat._row - 1));
        }
    }
    auto t_cofactor_mat(cofactor_mat.transpose());	// function
    return t_cofactor_mat;
};

template <typename T>
auto inverse(const Matrix<T>& mat) -> Matrix<T>
{
    const auto determinate = determine(mat, mat._row);
    if (determinate == 0)
    {
#if defined(MATH_EXCEPTION_ENABLE)
        throw std::out_of_range("Has no inverse");
#else
        return mat;
#endif
    }
    else if (mat._row == 1)
    {
        // Cofactor path degenerates for 1x1 (0x0 minor determinant is 0).
        Matrix<T> inv_m(1);
        inv_m[0][0] = T(1) / determinate;
        return inv_m;
    }
    else
    {
        auto inv_m = cofactor(mat) / determinate;
        return inv_m;
    }
};
} // namespace util
} // namespace common::math