// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Mode0-only diagnostic: why a certified world-queue program failed literalGraph.
// Mirrors the checks of nfs5_live_source::literalGraph in order and reports the
// first failing one plus the node signature, aggregated by text key.
#include <cstdio>
#include <cstring>
#include <cwchar>
#include "../producer/live_source.hpp"

namespace graph_reason {
inline const char *opName(nfs5_commands::Op op) {
    static const char *names[] = {"Unknown", "Provider", "IndexedPosition", "DirectPosition32", "DirectPosition40", "CustomPosition",
                                  "IndexedUV", "IndexedDiffuse", "DrawBase", "DrawExtended", "State", "Flags",
                                  "ConstantDiffuse", "LitDiffuse", "GeneratedUV"};
    const unsigned i = unsigned(op);
    return i < sizeof(names) / sizeof(*names) ? names[i] : "?";
}

// Writes "<reason> | topo=.. passes=.. effects=.. | op:canonical ..." into out.
inline void describe(const nfs5_commands::Snapshot &g, char *out, std::size_t size) {
    using namespace nfs5_commands;
    const char *reason = "accepted";
    unsigned positions = 0, flags = 0;
    if (!g.positions.known() || g.positions.indices == Invalid) reason = "positions-not-indexed";
    else if (g.inputCount > MaxVertices) reason = "too-many-vertices";
    else if (g.topology != 1 && g.topology != 3) reason = "topology";
    else if (!g.passCount || g.passCount > 2) reason = "pass-count";
    else if (g.effects != 0 && g.effects != FlagSemanticsUnknown) reason = "effects";
    else {
        for (unsigned i = 0; i < g.nodeCount && !std::strcmp(reason, "accepted"); ++i) {
            const auto &n = g.nodes[i];
            if (n.op == Op::ConstantDiffuse || n.op == Op::GeneratedUV || n.op == Op::LitDiffuse) continue;
            if (n.op == Op::IndexedPosition) { ++positions; if (n.dependencyCount != 2 || n.dependencies[1] != 0) reason = "position-dependencies"; }
            else if (n.op == Op::Flags) ++flags;
            else if (n.op != Op::Provider && n.op != Op::IndexedUV && n.op != Op::IndexedDiffuse && n.op != Op::DrawBase && n.op != Op::State) reason = "unsupported-node";
        }
        if (!std::strcmp(reason, "accepted") && positions != 1) reason = "position-count";
        for (unsigned i = 0; i < g.passCount && !std::strcmp(reason, "accepted"); ++i) {
            const auto &p = g.passes[i];
            if (p.generatedUV) continue;
            if (p.effects != g.effects) reason = "pass-effects";
            else if (p.descriptor == Invalid) reason = "pass-descriptor";
            else if (p.state == Invalid) reason = "pass-state";
            else if (!p.uv0.known()) reason = "pass-uv0";
            else if (!p.diffuse.known()) reason = "pass-diffuse";
        }
        if (!std::strcmp(reason, "accepted") && (flags || g.effects)) reason = "flags-pairing";
    }
    int used = std::snprintf(out, size, "%s | topo=%u corners=%u passes=%u effects=0x%x |", reason, g.topology, g.inputCount, g.passCount, g.effects);
    for (unsigned i = 0; i < g.nodeCount && used > 0 && std::size_t(used) < size; ++i) {
        const auto &n = g.nodes[i];
        used += std::snprintf(out + used, size - used, " %s:%06x", opName(n.op), n.canonical);
        if (n.op == Op::DrawBase && used > 0 && std::size_t(used) < size) {
            used += std::snprintf(out + used, size - used, "[");
            for (unsigned k = 0; k < n.dependencyCount && used > 0 && std::size_t(used) < size; ++k) {
                const auto *p = find(g, n.dependencies[k]);
                if (!p) used += std::snprintf(out + used, size - used, "%s-", k ? " " : "");
                else used += std::snprintf(out + used, size - used, "%s%s/%u/%u/%ub", k ? " " : "", opName(p->op), p->words[3], p->words[4],
                                           p->secondaryKnown ? p->secondary[0] : 0xffffffffu);
            }
            if (used > 0 && std::size_t(used) < size) used += std::snprintf(out + used, size - used, "]");
        }
        if (n.op == Op::LitDiffuse && used > 0 && std::size_t(used) < size) {
            const auto *p = n.dependencyCount ? find(g, n.dependencies[0]) : nullptr;
            used += std::snprintf(out + used, size - used, "[deps=%u stride=%u base=%s/%u/%u bytes=%u]", n.dependencyCount, n.words[5],
                                  p ? opName(p->op) : "-", p ? p->words[3] : 0, p ? p->words[4] : 0, p ? p->secondary[0] : 0);
        }
    }
    for (unsigned i = 0; i < g.passCount && used > 0 && std::size_t(used) < size; ++i)
        used += std::snprintf(out + used, size - used, " pass%u(lit=%u genUV=%u diff=%u)", i, g.passes[i].litNode ? 1 : 0, g.passes[i].generatedUV, g.passes[i].diffuse.known() ? 1 : 0);
}

struct Tally {
    static constexpr unsigned Max = 256;
    char keys[Max][512]{};
    unsigned counts[Max]{}, used = 0, overflow = 0;
    void add(const char *key) {
        for (unsigned i = 0; i < used; ++i) if (!std::strcmp(keys[i], key)) { ++counts[i]; return; }
        if (used == Max) { ++overflow; return; }
        std::snprintf(keys[used], sizeof(keys[used]), "%s", key); counts[used++] = 1;
    }
    void write(const wchar_t *path) const {
        FILE *f = _wfopen(path, L"w"); if (!f) return;
        for (unsigned i = 0; i < used; ++i) std::fprintf(f, "%u\t%s\n", counts[i], keys[i]);
        if (overflow) std::fprintf(f, "%u\toverflow\n", overflow);
        std::fclose(f);
    }
};
}
