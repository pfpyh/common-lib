#include <gtest/gtest.h>

#include <utility>

#include "common/extension/math/angle.hpp"
#include "common/extension/math/matrix.hpp"

namespace common::test
{
using math::Euler;
using math::Matrix;
using math::Quaternion;

TEST(Matrix, assignment_chaining)
{
    Matrix<double> a(2, 2);
    a[0][0] = 1;
    a[0][1] = 2;
    a[1][0] = 3;
    a[1][1] = 4;
    Matrix<double> b(2, 2);
    Matrix<double> c(2, 2);
    c = b = a;
    EXPECT_DOUBLE_EQ(b[1][1], 4);
    EXPECT_DOUBLE_EQ(c[0][1], 2);
    EXPECT_EQ(&(b = a), &b);
}

TEST(Matrix, construct_from_array)
{
    const double raw[2][4] = {{1, 2, 0, 0}, {3, 4, 0, 0}};
    Matrix<double> m(2, raw);
    EXPECT_DOUBLE_EQ(m[0][0], 1);
    EXPECT_DOUBLE_EQ(m[0][1], 2);
    EXPECT_DOUBLE_EQ(m[1][0], 3);
    EXPECT_DOUBLE_EQ(m[1][1], 4);
}

TEST(Matrix, move_transfers_ownership)
{
    Matrix<double> a(2, 2);
    a[0][0] = 5;
    a[1][1] = 6;
    Matrix<double> b(std::move(a));
    EXPECT_DOUBLE_EQ(b[0][0], 5);
    EXPECT_DOUBLE_EQ(b[1][1], 6);
    // moved-from object must destruct safely (nullptr storage)
}

TEST(Matrix, scalar_multiply_non_square)
{
    Matrix<double> m(2, 3);
    for(int r = 0; r < 2; ++r)
        for(int c = 0; c < 3; ++c)
            m[r][c] = r * 3 + c + 1;
    auto lhs = m * 2.0;
    auto rhs = 2.0 * m;
    EXPECT_EQ(lhs._row, 2);
    EXPECT_EQ(lhs._col, 3);
    EXPECT_EQ(rhs._row, 2);
    EXPECT_EQ(rhs._col, 3);
    EXPECT_DOUBLE_EQ(lhs[1][2], 12);
    EXPECT_DOUBLE_EQ(rhs[1][2], 12);
    EXPECT_DOUBLE_EQ(m[1][2], 6);
}

TEST(Matrix, inverse_determinant_one)
{
    // det == 1 but not identity: [[2,1],[1,1]], inverse is [[1,-1],[-1,2]]
    Matrix<double> m(2, 2);
    m[0][0] = 2;
    m[0][1] = 1;
    m[1][0] = 1;
    m[1][1] = 1;
    auto inv = m.inverse();
    EXPECT_DOUBLE_EQ(inv[0][0], 1);
    EXPECT_DOUBLE_EQ(inv[0][1], -1);
    EXPECT_DOUBLE_EQ(inv[1][0], -1);
    EXPECT_DOUBLE_EQ(inv[1][1], 2);
}

TEST(Matrix, assign_into_moved_from)
{
    Matrix<double> a(2, 2);
    a[0][0] = 1;
    a[0][1] = 2;
    a[1][0] = 3;
    a[1][1] = 4;
    Matrix<double> b(std::move(a));
    a = b;
    EXPECT_DOUBLE_EQ(a[0][0], 1);
    EXPECT_DOUBLE_EQ(a[1][1], 4);
}

TEST(Matrix, inverse_1x1)
{
    Matrix<double> m(1);
    m[0][0] = 2;
    auto inv = m.inverse();
    EXPECT_DOUBLE_EQ(inv[0][0], 0.5);
}

TEST(Matrix, construct_from_array_size_over_4_throws)
{
    double arr[5][4] = {};
    EXPECT_THROW(Matrix<double>(5, arr), std::out_of_range);
}

TEST(Matrix, angle_to_matrix_values)
{
    Euler e(0.1, 0.2, 0.3);
    auto em = e.to_matrix();
    EXPECT_EQ(em._row, 3);
    EXPECT_EQ(em._col, 1);
    EXPECT_DOUBLE_EQ(em[0][0], 0.1);
    EXPECT_DOUBLE_EQ(em[2][0], 0.3);

    Quaternion q(1.0, 0.0, 0.0, 0.0);
    auto qm = q.to_matrix();
    EXPECT_EQ(qm._row, 4);
    EXPECT_DOUBLE_EQ(qm[0][0], 1.0);
    EXPECT_DOUBLE_EQ(qm[3][0], 0.0);
}
} // namespace common::test
