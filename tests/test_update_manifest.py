"""Read signer metadata from old and current Android Build Tools output."""
import importlib.util
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("update_manifest", ROOT / "android/launcher/tools/update_manifest.py")
MANIFEST = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MANIFEST)


class UpdateManifestTest(unittest.TestCase):
    def test_signer_output_formats(self):
        badging = SimpleNamespace(returncode=0, stderr="", stdout=(
            "package: name='org.ut3.port' versionCode='10' versionName='0.6-dev'\n"
            "minSdkVersion:'26'\nnative-code: 'arm64-v8a'\n"))
        digest = "a1" * 32
        for prefix in ("Signer #1", "V3.0 Signer:", "V3.1 Signer:"):
            with self.subTest(prefix=prefix):
                signed = SimpleNamespace(returncode=0, stderr="", stdout=(
                    prefix + " certificate SHA-256 digest: " + digest.upper() + "\n"))
                with patch.object(MANIFEST, "tool", return_value="mock-tool"), \
                     patch.object(MANIFEST, "run", side_effect=[badging, signed]):
                    facts = MANIFEST.apk_facts(Path("release.apk"), Path("build-tools"))
                self.assertEqual(facts, {
                    "package": "org.ut3.port", "versionCode": 10, "versionName": "0.6-dev",
                    "minSdk": 26, "abis": ["arm64-v8a"], "signer": digest,
                })


if __name__ == "__main__":
    unittest.main()
