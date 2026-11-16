#pragma once

#include <array>

namespace cs::fm
{
    // The CS-6 chip is a 6-operator phase-modulation engine with 16 fixed
    // routing topologies ("algorithms"). This table is the single source of
    // truth for routing: both the render core and the UI diagram read it.
    //
    // Every operator can be phase-modulated by at most one other operator
    // (`inputFrom`), may reach the output bus (`carrier`), and one operator per
    // algorithm may self-modulate (`feedback`). The graph is acyclic: a
    // modulator always has a higher operator index than its target, so the
    // render core evaluates operators 5 -> 0 in a single reverse pass.
    inline constexpr int kNumOperators = 6;
    inline constexpr int kNumAlgorithms = 16;

    // Read-only view of one algorithm: which operator feeds each operator and
    // which operators are carriers.
    struct AlgorithmOp
    {
        int inputFrom = -1;    // operator index feeding this one, or -1
        bool carrier = false;  // operator reaches the output
        bool feedback = false; // self-feedback loop on this operator
    };

    struct AlgorithmGraph
    {
        std::array<AlgorithmOp, kNumOperators> ops;
    };

    // Clamped to 0..kNumAlgorithms-1.
    AlgorithmGraph algorithmGraph (int algorithm);

    // True if `op` (0-5) reaches the output under `algorithm`.
    bool algorithmOpIsCarrier (int algorithm, int op);
}
