#include "../../src/canvas/planar_tile.hpp"
#include "support.hpp"
#include <cmath>
#include <iostream>
#include <numeric>
using namespace retas::canvas;

int main() try {
    Tile<float, 4, work_edge> edge_tile(3, 7);
    auto* base = edge_tile.row(0, 0);
    require(std::uintptr_t(base) % page_alignment() == 0 && edge_tile.row(3, 6) == base + 81 &&
                edge_tile.bytes() == 84 * sizeof(float) && base[83] == 0,
            "incorrect planar edge storage");
    edge_tile.row(2, 4)[1] = .5f;
    auto copy = edge_tile;
    copy.row(2, 4)[1] = .75f;
    require(edge_tile.row(2, 4)[1] == .5f, "writing a tile changed another owner");
    constexpr int w = 263, h = 9, n = w * h;
    std::vector<float> a(n), b(n), dst(n), points(2 * n), rgba(n * 4), warped(n * 4);
    for (int i = 0; i < n; ++i) {
        a[i] = (i % 32) / 32.f;
        b[i] = (i % 16) / 16.f;
    }
    for (auto mode : {Blend::Screen, Blend::Multiply, Blend::Overlay}) {
        blend(mode, a, b, dst);
        for (int i = 0; i < n; ++i) {
            auto expected = mode == Blend::Screen     ? 1 - (1 - a[i]) * (1 - b[i])
                            : mode == Blend::Multiply ? a[i] * b[i]
                            : a[i] < .5f              ? 2 * a[i] * b[i]
                                                      : 1 - 2 * (1 - a[i]) * (1 - b[i]);
            require(dst[i] == expected, "SIMD span or scalar tail changed a channel");
        }
    }
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < n; ++i)
            rgba[c * n + i] = c * 4.f + i / 4096.f;
    affine_map({1, 0, .25, 0, 1, .5}, 0, 0, w, h, points);
    sample_rgba(rgba, w, h, points, warped, w, h);
    sample_alpha(std::span{rgba}.first(n), w, h, points, dst, w, h);
    require(std::equal(dst.begin(), dst.end(), warped.begin()), "scalar mask sampling differs from RGBA");
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto i = y * w + x;
            require(points[i] == x + .75f && points[n + i] == y + 1.f, "incorrect pixel center");
            for (int c = 0; c < 4; ++c) {
                auto expected = rgba[c * n + i] + ((x == w - 1 ? 0 : .25f) + (y == h - 1 ? 0 : .5f * w)) / 4096.f;
                require(warped[c * n + i] == expected, "map samples changed at a row or edge");
            }
        }
    std::fill(a.begin(), a.end(), 0);
    std::fill(b.begin(), b.end(), 0);
    a[0] = 1;
    for (int y = 0; y < h; ++y)
        b[y * w + 128] = 1;
    flood(a, b, dst, w, h);
    require(std::accumulate(dst.begin(), dst.end(), 0.f) == 128 * h, "barrier leaked across a tile");
    a[261] = 1;
    flood(a, b, dst, w, h);
    require(std::accumulate(dst.begin(), dst.end(), 0.f) == n - h, "frontiers did not merge");
    a[261] = 0;
    b[1] = b[w] = 1;
    flood(a, b, dst, w, h);
    require(std::accumulate(dst.begin(), dst.end(), 0.f) == 1, "4-connectivity crossed a diagonal");
    flood(a, b, dst, w, h, true);
    require(std::accumulate(dst.begin(), dst.end(), 0.f) == 128 * h - 2, "8-connectivity missed a diagonal");
    std::vector<std::uint8_t> labels(n);
    std::vector<double> weights(n);
    labels[0] = labels[8 * w + 131] = labels[6 * w + 261] = 1;
    labels[112] = labels[5 * w + 262] = 2;
    boundary_weights(labels, weights, w, h);
    for (int i = 0; i < n; ++i) {
        auto distance = [&](int j) { return std::hypot(double(i % w - j % w), double(i / w - j / w)); };
        auto a = std::min({distance(0), distance(8 * w + 131), distance(6 * w + 261)});
        auto b = std::min(distance(112), distance(5 * w + 262));
        require(std::abs(weights[i] - a / (a + b)) < 1e-14, "nearest contour weights or exterior padding");
    }
    labels[112] = labels[5 * w + 262] = 0;
    refused([&] { boundary_weights(labels, weights, w, h); }, "missing contour color was allowed");
    std::stop_source cancel;
    // Independent 4/8-neighbour pixel walk, including blocked seeds,
    // a diagonal-only bridge and non-square crops on both sides of a tile.
    for (auto [cols, rows] : std::array<std::pair<int, int>, 3>{{{255, 257}, {257, 256}, {847, 521}}}) {
        for (bool diagonal : {false, true})
            for (int salt = 0; salt < 3; ++salt) {
                std::size_t size = std::size_t(cols) * rows;
                std::vector<float> seeds(size), walls(size), truth(size), got(size);
                std::vector<int> queue;
                unsigned random = 123;
                for (int y = 0; y < rows; ++y)
                    for (int x = 0; x < cols; ++x) {
                        auto i = y * cols + x;
                        random = random * 1664525u + 1013904223u;
                        walls[i] = salt == 0 ? x == y : salt == 1 ? (x + y) % 2 : (random & 65535u) < 22000;
                        if ((x == 0 && y == 0) || (x == cols - 1 && y == rows - 1) || (salt == 2 && i % 17089 == 0))
                            seeds[i] = truth[i] = 1, queue.push_back(i);
                    }
                for (std::size_t j = 0; j < queue.size(); ++j) {
                    int x = queue[j] % cols, y = queue[j] / cols;
                    for (int dx = -1; dx < 2; ++dx)
                        for (int dy = -1; dy < 2; ++dy) {
                            if ((dx && dy && !diagonal) || unsigned(x + dx) >= unsigned(cols) ||
                                unsigned(y + dy) >= unsigned(rows))
                                continue;
                            int i = (y + dy) * cols + x + dx;
                            if (!walls[i] && !truth[i]) {
                                truth[i] = 1;
                                queue.push_back(i);
                            }
                        }
                }
                flood(seeds, walls, got, cols, rows, diagonal);
                std::vector<std::uint8_t> starts(seeds.begin(), seeds.end()), fences(walls.begin(), walls.end()),
                    bitmask(size);
                flood_binary(starts, fences, bitmask, cols, rows, diagonal, {});
                require(std::ranges::equal(bitmask, truth), "byte flood disagrees with pixel traversal");
                require(got == truth, "wrong connectivity at an image edge, blocked seed or diagonal");
            }
    }
    cancel.request_stop();
    refused([&] { boundary_weights(labels, weights, w, h, cancel.get_token()); }, "cancelled distance transform");
    refused([&] { flood(a, b, dst, w, h, false, cancel.get_token()); }, "cancelled flood");
    refused([&] { sample_rgba(a, w, h, points, warped, w, h); }, "short source");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
