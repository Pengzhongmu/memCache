#!/usr/bin/env python3
"""Simulate allocation strategies: pure random vs two-choice vs weighted."""

import random
import statistics
from dataclasses import dataclass
from typing import List, Callable

random.seed(42)


@dataclass
class Rank:
    id: int
    capacity: int
    used: int = 0

    def free(self) -> int:
        return self.capacity - self.used

    def alloc(self, size: int) -> bool:
        if self.free() >= size:
            self.used += size
            return True
        return False

    def free_blob(self, size: int):
        self.used = max(0, self.used - size)


@dataclass
class Blob:
    rank_idx: int
    size: int
    lifetime: int


def alloc_pure_random(ranks: List[Rank], size: int) -> int:
    """Current algorithm: shuffle, try in order until success. Returns rank_idx or -1."""
    indices = list(range(len(ranks)))
    random.shuffle(indices)
    for i in indices:
        if ranks[i].alloc(size):
            return i
    return -1


def alloc_two_choice(ranks: List[Rank], size: int) -> int:
    """Pick 2 random ranks, choose the one with more free space."""
    available = [i for i, r in enumerate(ranks) if r.free() >= size]
    if not available:
        return -1
    if len(available) == 1:
        ranks[available[0]].alloc(size)
        return available[0]

    i1 = random.choice(available)
    i2 = random.choice(available)
    while i2 == i1 and len(available) > 1:
        i2 = random.choice(available)

    chosen = i1 if ranks[i1].free() > ranks[i2].free() else i2
    ranks[chosen].alloc(size)
    return chosen


def alloc_weighted(ranks: List[Rank], size: int) -> int:
    """Weighted random by free space."""
    available = [(i, r.free()) for i, r in enumerate(ranks) if r.free() >= size]
    if not available:
        return -1

    total = sum(w for _, w in available)
    r = random.uniform(0, total)
    cumulative = 0
    for i, w in available:
        cumulative += w
        if r <= cumulative:
            ranks[i].alloc(size)
            return i
    # fallback: last one
    i = available[-1][0]
    ranks[i].alloc(size)
    return i


def simulate(strategy: Callable, ranks: List[Rank], num_ops: int,
             alloc_prob: float = 0.6, min_size: int = 1, max_size: int = 500,
             max_lifetime: int = 200, free_prob: float = 0.3):
    """Run a simulation of alloc/free operations with proper blob tracking."""
    blobs: List[Blob] = []
    failures = 0
    allocations = 0

    for _ in range(num_ops):
        # free expired blobs
        blobs = [b for b in blobs if b.lifetime > 0]

        if random.random() < alloc_prob or not blobs:
            # Alloc
            size = random.randint(min_size, max_size)
            idx = strategy(ranks, size)
            if idx >= 0:
                lifetime = random.randint(10, max_lifetime)
                blobs.append(Blob(idx, size, lifetime))
                allocations += 1
            else:
                failures += 1
        else:
            # Free a random blob
            if blobs:
                bi = random.randrange(len(blobs))
                blob = blobs.pop(bi)
                ranks[blob.rank_idx].free_blob(blob.size)

        # Decay lifetimes
        for b in blobs:
            b.lifetime -= 1

    # Final: free all remaining to get accurate usage (not relevant for balance)
    final_usages = [r.used / r.capacity * 100 for r in ranks]
    for b in blobs:
        ranks[b.rank_idx].free_blob(b.size)

    return {
        "allocations": allocations,
        "failures": failures,
        "failure_rate": failures / (allocations + failures) * 100 if (allocations + failures) > 0 else 0,
        "mean_usage": statistics.mean(final_usages),
        "std_usage": statistics.stdev(final_usages) if len(final_usages) > 1 else 0,
        "max_usage": max(final_usages),
        "min_usage": min(final_usages),
        "spread": max(final_usages) - min(final_usages),
    }


def main():
    # 8 ranks, heterogeneous capacities (like real deployment)
    capacities = [10000, 20000, 5000, 15000, 8000, 30000, 12000, 6000]

    # Use alloc/free cycle to reach steady state before measuring
    configs = [
        # (name, num_ops, alloc_prob, min_size, max_size, max_lifetime)
        ("Light load", 50000, 0.55, 1, 200, 300),
        ("Medium load", 50000, 0.60, 10, 500, 200),
        ("Heavy load", 50000, 0.70, 50, 1000, 150),
    ]

    strategies = [
        ("Pure Random (current)", alloc_pure_random),
        ("Two-Choice", alloc_two_choice),
        ("Weighted", alloc_weighted),
    ]

    for cfg_name, num_ops, ap, mn, mx, lt in configs:
        print(f"\n=== {cfg_name} (ops={num_ops}, alloc_prob={ap}, size=[{mn},{mx}], lifetime={lt}) ===")
        print(f"{'Strategy':<30} {'Fail%':>7} {'Mean%':>7} {'Std%':>7} {'Min%':>7} {'Max%':>7} {'Spread%':>8}")
        print("-" * 80)

        for name, fn in strategies:
            ranks = [Rank(i, c) for i, c in enumerate(capacities)]
            random.seed(42)
            r = simulate(fn, ranks, num_ops, alloc_prob=ap, min_size=mn, max_size=mx, max_lifetime=lt)
            print(f"{name:<30} {r['failure_rate']:6.2f}% {r['mean_usage']:6.1f}% {r['std_usage']:6.1f}% "
                  f"{r['min_usage']:6.1f}% {r['max_usage']:6.1f}% {r['spread']:7.1f}%")

    # Extreme: high pressure, few frees
    print(f"\n=== Extreme pressure (few frees, ops=20000) ===")
    print(f"{'Strategy':<30} {'Fail%':>7} {'Mean%':>7} {'Std%':>7} {'Min%':>7} {'Max%':>7} {'Spread%':>8}")
    print("-" * 80)
    for name, fn in strategies:
        ranks = [Rank(i, c) for i, c in enumerate(capacities)]
        random.seed(42)
        r = simulate(fn, ranks, 20000, alloc_prob=0.85, min_size=100, max_size=800, max_lifetime=50)
        print(f"{name:<30} {r['failure_rate']:6.2f}% {r['mean_usage']:6.1f}% {r['std_usage']:6.1f}% "
              f"{r['min_usage']:6.1f}% {r['max_usage']:6.1f}% {r['spread']:7.1f}%")


if __name__ == "__main__":
    main()
