"""Final-component pair metrics; no model, fixture selection, or thresholds.

Each execution is an isolated clustering population. Filter report-only rows
before clustering. A language slice projects already computed components; it
must never recluster the selected rows. Undefined ratios are represented by None.
"""
from collections import Counter
from dataclasses import dataclass
from typing import Hashable, Iterable


@dataclass(frozen=True)
class Row:
    id: Hashable
    entity: Hashable
    cluster: Hashable
    execution: Hashable = "default"
    language: str = "EN"


@dataclass(frozen=True)
class Counts:
    tp: int
    fp: int
    fn: int

    @property
    def precision(self):
        return self.tp / (self.tp + self.fp) if self.tp + self.fp else None

    @property
    def recall(self):
        return self.tp / (self.tp + self.fn) if self.tp + self.fn else None


def _choose2(n):
    return n * (n - 1) // 2


def _counts(rows):
    truth = Counter((r.execution, r.entity) for r in rows)
    predicted = Counter((r.execution, r.cluster) for r in rows)
    cells = Counter((r.execution, r.entity, r.cluster) for r in rows)
    tp = sum(map(_choose2, cells.values()))
    return Counts(tp, sum(map(_choose2, predicted.values())) - tp,
                  sum(map(_choose2, truth.values())) - tp)


def pair_counts(rows: Iterable[Row], *, language=None, mixed=False):
    rows = list(rows)
    keys = [(r.execution, r.id) for r in rows]
    if len(set(keys)) != len(keys):
        raise ValueError("duplicate row ID within execution")
    if language is not None and mixed:
        raise ValueError("language and mixed are mutually exclusive")
    if language is not None:
        return _counts([r for r in rows if r.language == language])
    all_counts = _counts(rows)
    if not mixed:
        return all_counts
    same = [_counts([r for r in rows if r.language == lang]) for lang in {r.language for r in rows}]
    return Counts(all_counts.tp - sum(c.tp for c in same),
                  all_counts.fp - sum(c.fp for c in same),
                  all_counts.fn - sum(c.fn for c in same))


def components(population, edges):
    """Reference connected components on an explicitly prefiltered population.

    Edges touching excluded rows cannot bridge retained rows. Returned labels
    are opaque; consumers should compare membership, not label ordering.
    """
    population = list(population)
    if len(set(population)) != len(population):
        raise ValueError("duplicate row ID")
    parent = {row: row for row in population}

    def root(row):
        while parent[row] != row:
            parent[row] = parent[parent[row]]
            row = parent[row]
        return row

    for a, b in edges:
        if a in parent and b in parent:
            parent[root(b)] = root(a)
    return {row: root(row) for row in population}
