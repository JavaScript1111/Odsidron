#!/usr/bin/env python3
"""AI model list invariants.

The AI picker shows a small curated list of OpenRouter ids. Free ids get retired all
the time, and an id that the catalogue no longer has answers 404 - which is what made
"half of the models are missing". So the list must only ever hold free ids, the default
model must be one of them, and the picker must keep a way out to the live catalogue.
Ids were last reconciled with https://openrouter.ai/api/v1/models on 2026-12-24.
"""
import re
import sys

HPP = "android/app/src/main/cpp/studio_app.hpp"
CPP = "android/app/src/main/cpp/studio_app.cpp"
JAVA = "android/app/src/main/java/com/obsidiancore/studio/MainActivity.java"


def main() -> int:
    hpp = open(HPP, encoding="utf-8").read()
    cpp = open(CPP, encoding="utf-8").read()
    java = open(JAVA, encoding="utf-8").read()

    m = re.search(r'aiModel\s*=\s*"([^"]+)"', hpp)
    assert m, "default AI model is not set"
    default = m.group(1)
    assert default.endswith(":free"), "default AI model is not a free id: " + default

    body = re.search(r"kCurated\[\]\s*=\s*\{(.*?)\};", cpp, re.S)
    assert body, "kCurated is missing"
    ids = re.findall(r'"([^"]+)"', body.group(1))
    assert len(ids) >= 4, "curated model list got too small"
    bad = [i for i in ids if not i.endswith(":free")]
    assert not bad, "curated list contains non-free ids: " + ", ".join(bad)
    assert len(ids) == len(set(ids)), "curated list has duplicates"
    assert default in ids, "default model " + default + " is not in kCurated"

    # The live catalogue is the only source of truth, so the picker must keep offering it
    # and the Java side must filter it down to the free tier.
    for needle, where in (("Other id...", cpp), ("Fetch free", cpp), ('endsWith(":free")', java)):
        assert needle in where, "AI model picker lost " + needle
    assert "nativeCbAiModels" in java, "AI model fetch bridge is missing"

    print("model list ok:", len(ids), "free ids, default", default)
    return 0


if __name__ == "__main__":
    sys.exit(main())
