#!/usr/bin/env python3
"""Read-only check of resolved sdkconfig against an inactive design contract.

Does not build, sign, flash, program fuses or authorize provisioning.
"""
import argparse
import json
from pathlib import Path
import re
import sys

CONTRACT = Path(__file__).resolve().parents[1] / "firmware/security/production.contract.json"


def parse_config(text):
    config = {}
    for line in text.splitlines():
        match = re.fullmatch(r"(CONFIG_[A-Za-z0-9_]+)=(.*)", line)
        if match:
            key, value = match.groups()
        else:
            match = re.fullmatch(r"# (CONFIG_[A-Za-z0-9_]+) is not set", line)
            if not match:
                continue
            key, value = match.group(1), "n"
        if key in config:
            raise ValueError("duplicate configuration symbol: " + key)
        config[key] = value
    return config


def validate(config, contract, rom_policy):
    if rom_policy not in contract["rom_choices"]:
        raise ValueError("explicit ROM policy required")
    issues = []
    for key, expected in contract["required"].items():
        actual = config.get(key)
        if key == "CONFIG_PARTITION_TABLE_OFFSET":
            try:
                equal = int(actual, 0) == int(expected, 0)
            except (ValueError, TypeError):
                equal = False
        else:
            equal = actual == expected
        if not equal:
            issues.append(key + " does not match candidate requirement")
    for key in contract["not_enabled"]:
        # Hidden or disabled Kconfig booleans may be omitted from sdkconfig.
        if config.get(key, "n") != "n":
            issues.append(key + " must not be enabled")
    for choice, key in contract["rom_choices"].items():
        if choice == rom_policy:
            if config.get(key) != "y":
                issues.append(key + " must match the explicitly selected ROM policy")
        elif config.get(key, "n") != "n":
            issues.append(key + " conflicts with selected ROM policy")
    return issues


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdkconfig", help="resolved sdkconfig from a separate reviewed build")
    parser.add_argument("--rom-policy", required=True, choices=("secure", "disabled"),
                        help="candidate policy to compare, NOT a provisioning authorization")
    args = parser.parse_args(argv)
    try:
        contract = json.loads(CONTRACT.read_text(encoding="utf-8"))
        config = parse_config(Path(args.sdkconfig).read_text(encoding="utf-8"))
        issues = validate(config, contract, args.rom_policy)
    except (OSError, ValueError, KeyError) as exc:
        print("Cannot validate configuration:", type(exc).__name__, file=sys.stderr)
        return 2
    if issues:
        for issue in issues:
            print("FAIL:", issue)
        return 1
    print("Candidate configuration text matches the contract.")
    print("NOT hardware evidence, signed-image verification, or provisioning approval.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
