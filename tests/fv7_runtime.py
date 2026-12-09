"""Shared runtime runner for FV7's before/after assertion probes."""
import os
import subprocess


def run(binary, env=None):
    runtime = dict(os.environ if env is None else env)
    expected_failure = bool(runtime.get("FV7_EXPECT_FAILURES"))
    result = subprocess.run([str(binary)], env=runtime, text=True, capture_output=True, timeout=30)
    if expected_failure:
        assert result.returncode != 0, "baseline unexpectedly passed"
        assert "Assertion" in result.stderr or "assertion" in result.stderr, result.stderr
        print("EXPECTED baseline failure:", result.stderr.splitlines()[0], flush=True)
    else:
        print(result.stdout, end="", flush=True)
        if result.returncode:
            print(result.stderr, end="", flush=True)
            result.check_returncode()
