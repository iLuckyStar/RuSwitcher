#!/usr/bin/env python3
"""Stream corpus prefixes through the actual native executable to measure
exact false-switch rate and mistyped recall (including Russian punctuation-key letters).
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True
import generate_instant_tables as gen


def hex_units(word: str) -> str:
    return "".join(f"{ord(c):04x}" for c in word)


def cases(words, partition):
    en_to_ru = dict(zip(gen.EN_KEYS, gen.RU_KEYS))
    ru_to_en = dict(zip(gen.RU_KEYS, gen.EN_KEYS))
    for lang in ("en", "ru"):
        mapping = en_to_ru if lang == "en" else ru_to_en
        for word in words[lang]:
            if partition != "all" and gen.split(word) != partition:
                continue
            converted = "".join(mapping[c] for c in word)
            for n in range(3, min(6, len(word)) + 1):
                a, b = word[:n], converted[:n]
                yield lang, word, (
                    n,
                    f"{lang} {hex_units(a)} {hex_units(b)}\n",
                    f"{'ru' if lang == 'en' else 'en'} {hex_units(b)} {hex_units(a)}\n",
                )


def evaluate(executable: Path, words, partition: str):
    seen = {"en": set(), "ru": set()}
    false_sw = {"en": set(), "ru": set()}
    caught = {"en": set(), "ru": set()}
    first_hit = {"en": {}, "ru": {}}
    batch = []

    def flush():
        if not batch:
            return
        wire = "".join(item[1] + item[2] for _, _, item in batch).encode("ascii")
        result = subprocess.run([str(executable), "--stream"], input=wire, capture_output=True, check=True)
        replies = result.stdout.splitlines()
        if len(replies) != len(batch) * 2:
            raise ValueError("Invalid native streaming protocol output")
        for i, (lang, word, item) in enumerate(batch):
            if replies[2 * i] == b"1":
                false_sw[lang].add(word)
            if replies[2 * i + 1] == b"1":
                caught[lang].add(word)
                first_hit[lang].setdefault(word, item[0])
        batch.clear()

    for lang, word, item in cases(words, partition):
        seen[lang].add(word)
        batch.append((lang, word, item))
        if len(batch) == 2048:
            flush()
    flush()

    metrics = {}
    for lang in ("en", "ru"):
        count = len(seen[lang])
        metrics[lang] = {
            "words": count,
            "correct_layout_false_switch_words": len(false_sw[lang]),
            "correct_layout_false_switch_percent": round(100.0 * len(false_sw[lang]) / count, 4),
            "mistyped_layout_detected_words": len(caught[lang]),
            "mistyped_layout_detected_percent_all_words": round(100.0 * len(caught[lang]) / count, 2),
            "mean_first_trigger_length": round(
                sum(first_hit[lang].values()) / len(first_hit[lang]), 2
            ) if first_hit[lang] else None,
            "false_switch_examples": sorted(false_sw[lang])[:20],
        }
    return {"partition": partition, "metrics": metrics}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--partition", choices=("dev", "test", "both", "all"), default="both")
    parser.add_argument("--summary", action="store_true")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()

    words = gen.load_words()
    executable = args.executable.resolve()
    parts = ("dev", "test") if args.partition == "both" else (args.partition,)
    results = [evaluate(executable, words, p) for p in parts]

    if args.check:
        for result in results:
            for lang, (max_false, min_detected) in {"en": (0.20, 88.0), "ru": (0.15, 85.0)}.items():
                m = result["metrics"][lang]
                if (
                    m["correct_layout_false_switch_percent"] > max_false
                    or m["mistyped_layout_detected_percent_all_words"] < min_detected
                ):
                    raise SystemExit(
                        f"Regression budget failed ({result['partition']} {lang}): "
                        f"FP={m['correct_layout_false_switch_percent']}% (max {max_false}%), "
                        f"Recall={m['mistyped_layout_detected_percent_all_words']}% (min {min_detected}%)"
                    )

    if args.summary:
        for r in results:
            for m in r["metrics"].values():
                del m["false_switch_examples"]

    print(json.dumps({"results": results}, indent=2, ensure_ascii=True, sort_keys=True))


if __name__ == "__main__":
    main()
