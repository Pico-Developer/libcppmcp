// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "Math3D.h"

#include <cmath>
#include <jsoncons/json.hpp>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Math3DServerExample {

namespace {

bool multiplicationOverflows(std::size_t left, std::size_t right) {
  return right != 0 && left > std::numeric_limits<std::size_t>::max() / right;
}

}  // namespace

Matrix::Matrix() : rows_(0), columns_(0) {}

Matrix::Matrix(std::size_t rows, std::size_t columns,
               std::vector<double> values)
    : rows_(rows), columns_(columns), values_(std::move(values)) {
  if (rows == 0 || columns == 0 || multiplicationOverflows(rows, columns) ||
      values_.size() != rows * columns) {
    throw std::invalid_argument("invalid matrix dimensions");
  }
}

std::size_t Matrix::rows() const { return rows_; }

std::size_t Matrix::columns() const { return columns_; }

double Matrix::at(std::size_t row, std::size_t column) const {
  return values_.at(row * columns_ + column);
}

jsoncons::json Matrix::toJson() const {
  jsoncons::json rows(jsoncons::json_array_arg);
  rows.reserve(rows_);
  for (std::size_t row = 0; row < rows_; ++row) {
    jsoncons::json values(jsoncons::json_array_arg);
    values.reserve(columns_);
    for (std::size_t column = 0; column < columns_; ++column) {
      values.push_back(at(row, column));
    }
    rows.push_back(std::move(values));
  }
  return rows;
}

bool parseMatrix(const jsoncons::json &value, const std::string &name,
                 std::size_t max_elements, Matrix &matrix, std::string &error) {
  if (!value.is_array() || value.empty()) {
    error = name + " must be a non-empty array of rows";
    return false;
  }

  const std::size_t rows = value.size();
  std::size_t columns = 0;
  std::vector<double> values;
  for (const jsoncons::json &row : value.array_range()) {
    if (!row.is_array() || row.empty()) {
      error = name + " rows must be non-empty arrays";
      return false;
    }
    if (columns == 0) {
      columns = row.size();
      if (multiplicationOverflows(rows, columns) ||
          rows * columns > max_elements) {
        error = name + " exceeds the sample's matrix size limit";
        return false;
      }
      values.reserve(rows * columns);
    } else if (row.size() != columns) {
      error = name + " must be rectangular";
      return false;
    }

    for (const jsoncons::json &element : row.array_range()) {
      if (!element.is_number()) {
        error = name + " values must be numbers";
        return false;
      }
      const double number = element.as<double>();
      if (!std::isfinite(number)) {
        error = name + " values must be finite";
        return false;
      }
      values.push_back(number);
    }
  }

  matrix = Matrix(rows, columns, std::move(values));
  return true;
}

Matrix multiply(const Matrix &left, const Matrix &right) {
  if (left.columns() != right.rows()) {
    throw std::invalid_argument("matrix dimensions are incompatible");
  }
  if (multiplicationOverflows(left.rows(), right.columns())) {
    throw std::overflow_error("matrix product is too large");
  }

  std::vector<double> values(left.rows() * right.columns(), 0.0);
  for (std::size_t row = 0; row < left.rows(); ++row) {
    for (std::size_t inner = 0; inner < left.columns(); ++inner) {
      const double left_value = left.at(row, inner);
      for (std::size_t column = 0; column < right.columns(); ++column) {
        values[row * right.columns() + column] +=
            left_value * right.at(inner, column);
      }
    }
  }
  return Matrix(left.rows(), right.columns(), std::move(values));
}

std::vector<double> transformVector(const Matrix &matrix,
                                    const std::vector<double> &vector) {
  if (matrix.rows() != 4 || matrix.columns() != 4 || vector.size() != 4) {
    throw std::invalid_argument(
        "transformVector requires a 4x4 matrix and four values");
  }

  std::vector<double> result(4, 0.0);
  for (std::size_t row = 0; row < 4; ++row) {
    for (std::size_t column = 0; column < 4; ++column) {
      result[row] += matrix.at(row, column) * vector[column];
    }
  }
  return result;
}

bool parseVector(const jsoncons::json &value, const std::string &name,
                 std::size_t expected_size, std::vector<double> &vector,
                 std::string &error) {
  if (!value.is_array() || value.size() != expected_size) {
    error = name + " must contain exactly " + std::to_string(expected_size) +
            " numbers";
    return false;
  }

  vector.clear();
  vector.reserve(expected_size);
  for (const jsoncons::json &element : value.array_range()) {
    if (!element.is_number()) {
      error = name + " values must be numbers";
      return false;
    }
    const double number = element.as<double>();
    if (!std::isfinite(number)) {
      error = name + " values must be finite";
      return false;
    }
    vector.push_back(number);
  }
  return true;
}

}  // namespace Math3DServerExample
