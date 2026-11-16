#include "AlgorithmInfo.h"

#include <cstddef>  // std::size_t

namespace cs::fm
{
    namespace
    {
        // Original CS-6 routing table. For each algorithm:
        //   input[op] = operator index that phase-modulates `op`, or -1.
        //   carriers  = bitmask of operators summed to the output (bit op).
        //   feedback  = bitmask of operators with a self-modulation loop.
        //
        // Invariant enforced by construction: input[op] > op whenever set, so a
        // single pass from operator 5 down to 0 evaluates sources first.
        struct AlgDef
        {
            int input[kNumOperators];
            unsigned carrierMask;
            unsigned feedbackMask;
        };

        constexpr AlgDef kAlgorithms[kNumAlgorithms] = {
            //  0    1    2    3    4    5    carriers  feedback
            { {  1,   2,   3,   4,   5,  -1 }, 0x01u, 0x20u }, // 1  six-op stack
            { {  1,   2,   3,   4,   5,  -1 }, 0x03u, 0x20u }, // 2  stack, op1 tap
            { {  1,   2,  -1,   4,   5,  -1 }, 0x09u, 0x20u }, // 3  two 3-stacks
            { {  1,   2,  -1,   4,   5,  -1 }, 0x1Bu, 0x20u }, // 4  two stacks + taps
            { {  1,   2,   3,  -1,   5,  -1 }, 0x19u, 0x20u }, // 5  4-stack + 2-stack
            { {  1,  -1,   3,  -1,   5,  -1 }, 0x15u, 0x20u }, // 6  three 2-stacks
            { {  1,  -1,   3,  -1,   5,  -1 }, 0x3Fu, 0x20u }, // 7  three 2-stacks, all out
            { {  1,   2,   3,   4,   5,  -1 }, 0x3Fu, 0x20u }, // 8  six-op stack, all out
            { {  1,  -1,   3,   4,   5,  -1 }, 0x05u, 0x20u }, // 9  2-stack + 4-stack
            { { -1,   3,   4,   5,   5,  -1 }, 0x07u, 0x20u }, // 10 shared modulator
            { { -1,   2,   3,   4,   5,  -1 }, 0x03u, 0x20u }, // 11 5-stack + carrier
            { {  1,  -1,   3,  -1,  -1,  -1 }, 0x35u, 0x20u }, // 12 two 2-stacks + carriers
            { {  1,   2,   3,   4,   5,  -1 }, 0x21u, 0x20u }, // 13 stack + top tap
            { {  1,   2,  -1,   4,   5,  -1 }, 0x0Du, 0x20u }, // 14 two stacks + taps
            { {  1,   2,   3,  -1,   5,  -1 }, 0x11u, 0x20u }, // 15 4-stack + carrier
            { { -1,  -1,  -1,  -1,  -1,  -1 }, 0x3Fu, 0x01u }, // 16 six parallel carriers
        };

        int clampAlgorithm (int algorithm)
        {
            return algorithm < 0 || algorithm >= kNumAlgorithms ? 0 : algorithm;
        }
    }

    AlgorithmGraph algorithmGraph (int algorithm)
    {
        const auto& def = kAlgorithms[clampAlgorithm (algorithm)];

        AlgorithmGraph graph;

        for (int op = 0; op < kNumOperators; ++op)
        {
            auto& node = graph.ops[(size_t) op];
            node.inputFrom = def.input[op];
            node.carrier = (def.carrierMask & (1u << op)) != 0;
            node.feedback = (def.feedbackMask & (1u << op)) != 0;
        }

        return graph;
    }

    bool algorithmOpIsCarrier (int algorithm, int op)
    {
        if (op < 0 || op >= kNumOperators)
            return false;

        return (kAlgorithms[clampAlgorithm (algorithm)].carrierMask & (1u << op)) != 0;
    }
}
