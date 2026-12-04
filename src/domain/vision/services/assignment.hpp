#pragma once

#include <cstddef>
#include <limits>
#include <vector>

namespace sst::vision {

// Maximum-score rectangular assignment; callers append zero-score dummy columns.
namespace detail {
struct AssignmentState {
    std::vector<double> row_potential;
    std::vector<double> column_potential;
    std::vector<std::size_t> matched_row;
    std::vector<std::size_t> predecessor;
};

[[nodiscard]] inline auto FindAugmentingColumn(const std::vector<std::vector<double>>& scores,
                                               AssignmentState& state) -> std::size_t {
    const auto columns = scores.front().size();
    std::size_t column = 0;
    std::vector<double> best(columns + 1, std::numeric_limits<double>::infinity());
    std::vector<bool> visited(columns + 1, false);
    do {
        visited[column] = true;
        const auto active_row = state.matched_row[column];
        double delta = std::numeric_limits<double>::infinity();
        std::size_t next = 0;
        for (std::size_t candidate = 1; candidate <= columns; ++candidate) {
            if (visited[candidate]) {
                continue;
            }
            const double reduced = -scores[active_row - 1][candidate - 1] -
                                   state.row_potential[active_row] -
                                   state.column_potential[candidate];
            if (reduced < best[candidate]) {
                best[candidate] = reduced;
                state.predecessor[candidate] = column;
            }
            if (best[candidate] < delta) {
                delta = best[candidate];
                next = candidate;
            }
        }
        for (std::size_t candidate = 0; candidate <= columns; ++candidate) {
            if (visited[candidate]) {
                state.row_potential[state.matched_row[candidate]] += delta;
                state.column_potential[candidate] -= delta;
            } else {
                best[candidate] -= delta;
            }
        }
        column = next;
    } while (state.matched_row[column] != 0);
    return column;
}
}  // namespace detail

[[nodiscard]] inline auto BestAssignment(const std::vector<std::vector<double>>& scores)
    -> std::vector<std::size_t> {
    if (scores.empty()) {
        return {};
    }
    const auto rows = scores.size();
    const auto columns = scores.front().size();
    detail::AssignmentState state{
        std::vector<double>(rows + 1, 0), std::vector<double>(columns + 1, 0),
        std::vector<std::size_t>(columns + 1, 0), std::vector<std::size_t>(columns + 1, 0)};
    for (std::size_t row = 1; row <= rows; ++row) {
        state.matched_row[0] = row;
        auto column = detail::FindAugmentingColumn(scores, state);
        do {
            const auto previous = state.predecessor[column];
            state.matched_row[column] = state.matched_row[previous];
            column = previous;
        } while (column != 0);
    }
    return state.matched_row;
}

}  // namespace sst::vision
