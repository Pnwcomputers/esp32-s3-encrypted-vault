"""Synthetic tests of the candidate configuration contract, not SDK resolution."""
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.check_security_config import CONTRACT, parse_config, validate


def test_candidate_contract():
    contract = json.loads(CONTRACT.read_text(encoding="utf-8"))
    for choice, key in contract["rom_choices"].items():
        valid = dict(contract["required"])
        valid[key] = "y"
        assert not validate(valid, contract, choice)
        for required in contract["required"]:
            broken = valid.copy()
            del broken[required]
            assert validate(broken, contract, choice), required
        for disabled in contract["not_enabled"]:
            broken = valid.copy()
            broken[disabled] = "y"
            assert validate(broken, contract, choice), disabled
        broken = valid.copy()
        for other in contract["rom_choices"].values():
            broken[other] = "y"
        assert validate(broken, contract, choice)
        valid["CONFIG_PARTITION_TABLE_OFFSET"] = "65536"
        assert not validate(valid, contract, choice)


def test_parser():
    assert parse_config('CONFIG_IDF_TARGET="esp32s3"\n# CONFIG_SECURE_BOOT is not set\n') == {
        "CONFIG_IDF_TARGET": '"esp32s3"', "CONFIG_SECURE_BOOT": "n"}
    try:
        parse_config("CONFIG_SECURE_BOOT=y\n# CONFIG_SECURE_BOOT is not set\n")
    except ValueError:
        pass
    else:
        raise AssertionError("duplicate symbol accepted")


if __name__ == "__main__":
    test_candidate_contract()
    test_parser()
    print("Hardware configuration contract checks passed (synthetic configs only)")
