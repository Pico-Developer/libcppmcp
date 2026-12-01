// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <jsoncons/json.hpp>
#include <string>
#include <vector>

namespace Math3DServerExample {

/**
 * @brief Dense row-major matrix with finite double-precision values.
 */
class Matrix {
 public:
  /**
   * @brief Constructs an empty matrix.
   */
  Matrix();

  /**
   * @brief Constructs a dense matrix.
   * @param rows Number of rows.
   * @param columns Number of columns.
   * @param values Row-major values; size must equal `rows * columns`.
   */
  Matrix(std::size_t rows, std::size_t columns, std::vector<double> values);

  /**
   * @brief Returns the row count.
   * @return Number of matrix rows.
   */
  std::size_t rows() const;

  /**
   * @brief Returns the column count.
   * @return Number of matrix columns.
   */
  std::size_t columns() const;

  /**
   * @brief Reads one value.
   * @param row Zero-based row index.
   * @param column Zero-based column index.
   * @return Matrix value.
   */
  double at(std::size_t row, std::size_t column) const;

  /**
   * @brief Converts the matrix to nested JSON arrays.
   * @return Row-major JSON array of arrays.
   */
  jsoncons::json toJson() const;

 private:
  std::size_t rows_;
  std::size_t columns_;
  std::vector<double> values_;
};

/**
 * @brief Parses a finite rectangular matrix from nested JSON arrays.
 * @param value Candidate matrix.
 * @param name Field name used in errors.
 * @param max_elements Maximum accepted element count.
 * @param matrix Parsed matrix.
 * @param error Human-readable validation error.
 * @return True on success.
 */
bool parseMatrix(const jsoncons::json &value, const std::string &name,
                 std::size_t max_elements, Matrix &matrix, std::string &error);

/**
 * @brief Multiplies two compatible matrices.
 * @param left Left matrix.
 * @param right Right matrix.
 * @return Product matrix.
 */
Matrix multiply(const Matrix &left, const Matrix &right);

/**
 * @brief Multiplies a 4x4 transform by a homogeneous 4D vector.
 * @param matrix 4x4 matrix.
 * @param vector Four-element vector.
 * @return Four-element transformed vector.
 */
std::vector<double> transformVector(const Matrix &matrix,
                                    const std::vector<double> &vector);

/**
 * @brief Parses a fixed-length finite numeric vector.
 * @param value Candidate array.
 * @param name Field name used in errors.
 * @param expected_size Required element count.
 * @param vector Parsed vector.
 * @param error Human-readable validation error.
 * @return True on success.
 */
bool parseVector(const jsoncons::json &value, const std::string &name,
                 std::size_t expected_size, std::vector<double> &vector,
                 std::string &error);

}  // namespace Math3DServerExample
