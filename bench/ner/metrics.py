"""Entity micro scores, with maximum one-to-one matching for overlap scores."""
from collections import defaultdict


def key(entity):
    return entity["type"], entity["start"], entity["end"]


def overlap_count(gold, predicted):
    matches = {}

    def augment(i, seen):
        p = predicted[i]
        for j, g in enumerate(gold):
            if j in seen or p["type"] != g["type"] or max(p["start"], g["start"]) >= min(p["end"], g["end"]):
                continue
            seen.add(j)
            if j not in matches or augment(matches[j], seen):
                matches[j] = i
                return True
        return False

    return sum(augment(i, set()) for i in range(len(predicted)))


def scores(counts):
    tp, predicted, gold, overlap = counts
    return dict(true_positive=tp, predicted=predicted, gold=gold,
                precision=tp / predicted if predicted else 0,
                recall=tp / gold if gold else 0,
                f1=2 * tp / (predicted + gold) if predicted + gold else 0,
                overlap_f1=2 * overlap / (predicted + gold) if predicted + gold else 0)


def evaluate(rows, predictions):
    if len(rows) != len(predictions):
        raise ValueError("Prediction count mismatch")
    totals = defaultdict(lambda: [0, 0, 0, 0])
    for row, entities in zip(rows, predictions):
        gold = row["gold"]
        for group, g, p in [("overall", gold, entities), ("language:" + row["language"], gold, entities),
                             ("dataset:" + row["dataset"], gold, entities)] + [
            ("type:" + kind, [e for e in gold if e["type"] == kind], [e for e in entities if e["type"] == kind])
            for kind in ("NAME", "ORGANIZATION", "LOCATION", "MISC")
        ]:
            # Entities form sets; duplicate predictions cannot earn additional matches.
            g = list({key(e): e for e in g}.values())
            p = list({key(e): e for e in p}.values())
            count = [len(set(map(key, g)) & set(map(key, p))), len(p), len(g), overlap_count(g, p)]
            totals[group] = [a + b for a, b in zip(totals[group], count)]
    return dict(overall=scores(totals["overall"]), **{
        "per_" + group: {k.split(":", 1)[1]: scores(v) for k, v in totals.items() if k.startswith(group + ":")}
        for group in ("language", "type", "dataset")})
