#include "io/csv.hpp"

#include <stdexcept>

namespace bond::io {

std::vector<std::vector<std::string>> parse_csv(std::string_view input) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> current_row;
    std::string field;
    bool in_quotes = false;
    bool field_started = false;

    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < input.size() && input[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                field.push_back(c);
            }
        } else {
            if (c == '"' && !field_started) {
                in_quotes = true;
                field_started = true;
            } else if (c == ',') {
                current_row.push_back(std::move(field));
                field.clear();
                field_started = false;
            } else if (c == '\r') {
                if (i + 1 < input.size() && input[i + 1] == '\n') {
                    ++i;
                }
                current_row.push_back(std::move(field));
                field.clear();
                field_started = false;
                rows.push_back(std::move(current_row));
                current_row.clear();
            } else if (c == '\n') {
                current_row.push_back(std::move(field));
                field.clear();
                field_started = false;
                rows.push_back(std::move(current_row));
                current_row.clear();
            } else {
                field.push_back(c);
                field_started = true;
            }
        }
    }

    if (in_quotes) {
        throw std::invalid_argument("Unterminated quoted field in CSV");
    }
    if (field_started || !current_row.empty()) {
        current_row.push_back(std::move(field));
        rows.push_back(std::move(current_row));
    }
    return rows;
}

std::string dump_csv(const std::vector<std::vector<std::string>>& rows) {
    std::string out;
    for (const auto& row : rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            if (i > 0) out.push_back(',');
            const std::string& cell = row[i];
            bool needs_quotes = cell.find_first_of(",\"\r\n") != std::string::npos;
            if (needs_quotes) {
                out.push_back('"');
                for (char c : cell) {
                    if (c == '"') out += "\"\"";
                    else out.push_back(c);
                }
                out.push_back('"');
            } else {
                out += cell;
            }
        }
        out.push_back('\n');
    }
    return out;
}

} // namespace bond::io
