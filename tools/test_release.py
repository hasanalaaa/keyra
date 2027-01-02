"""Run tools/release.sh against stand-ins. No network, signing key, ESP-IDF build or device."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest

SCRIPT = Path(__file__).with_name("release.sh")
STUBS = {
    "bin/idf.py": """while [ $# -gt 0 ]; do [ "$1" = -B ] && dir=$2; shift; done
mkdir -p "$dir/bootloader" "$dir/partition_table"
touch "$dir/bootloader/bootloader.bin" "$dir/partition_table/partition-table.bin" "$dir/ota_data_initial.bin"
echo '{"project_version": "1.2.3"}' > "$dir/project_description.json"
cd .. && eval "${DURING_BUILD:-}"
""",
    "bin/python": 'key=$(cat "$4"); [ "$key" = none ] || echo "Public key digest for block 0: $key"\n',
    "bin/node": "exit 0\n",
    "bin/gh": """case "$1 $2" in
  "run list") echo "${CI_PASSED:-1}" ;;
  "release view") exit 1 ;;
  "release download") while [ "$1" != --output ]; do shift; done; echo "${LAST_SIGNER:-owner}" > "$2" ;;
  "release create") echo "$@" > "$CREATED" ;;
esac
""",
    "repo/tools/sign_release.sh": 'echo "${SIGNER:-owner}" > "$1/keyra-signed.bin"\n',
    "repo/tools/build_boards.sh": """[ "$1" = --ids ] && { echo yd-esp32-s3; exit; }
mkdir -p "firmware/build-$1" && echo owner > "firmware/build-$1/keyra-signed.bin"
""",
}


class ReleaseTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.repo = self.root / "repo"
        self.created = self.root / "created"
        self.env = {"PATH": f"{self.root}/bin:{os.environ['PATH']}", "HOME": tmp.name, "CREATED": str(self.created),
                    "IDF_PATH": f"{self.root}/idf", "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull,
                    **{f"GIT_{who}_{key}": "test@example.invalid" for who in ("AUTHOR", "COMMITTER") for key in ("NAME", "EMAIL")}}
        for name, body in STUBS.items():
            self.write(name, "#!/usr/bin/env bash\nset -eu\n" + body).chmod(0o755)
        self.write("repo/tools/release.sh", SCRIPT.read_text()).chmod(0o755)
        self.write("repo/tools/check_release.py", "")
        self.write("repo/firmware/CMakeLists.txt", 'set(PROJECT_VER "1.2.3")\n')
        self.write("repo/firmware/boards/boards.json", "[]")
        self.write("repo/.gitignore", "firmware/build*/\n")
        self.write("repo/CHANGELOG.md", "## [1.2.3]\n\nNotes\n")
        self.git("init", "-q", "--bare", "-b", "main", "../origin")
        self.git("init", "-q", "-b", "main")
        self.git("remote", "add", "origin", "../origin")
        self.commit("release")
        self.git("push", "-q", "-u", "origin", "main")
        self.git("init", "-q", "../idf")
        self.git("-C", "../idf", "commit", "-q", "--allow-empty", "-m", "idf")
        self.git("-C", "../idf", "tag", "v6.0.2")

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def git(self, *args):
        return subprocess.run(["git", *args], cwd=self.repo, env=self.env, check=True, capture_output=True, text=True).stdout.strip()

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", message)

    def release(self, **env):
        return subprocess.run(["bash", "tools/release.sh"], cwd=self.repo, env={**self.env, **env}, capture_output=True, text=True)

    def refused(self, reason, **env):
        result = self.release(**env)
        self.assertFalse(self.created.exists(), "a release was published")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(reason, result.stderr)

    def test_publishes_the_commit_it_built(self):
        result = self.release()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(f"v1.2.3 --target {self.git('rev-parse', 'HEAD')} ", self.created.read_text())

    def test_a_pushed_branch_is_not_main(self):
        self.git("checkout", "-q", "-b", "feature")
        self.commit("not merged")
        self.git("push", "-q", "-u", "origin", "feature")
        self.refused("not origin/main")

    def test_ci_must_have_passed(self):
        self.refused("CI has not passed", CI_PASSED="0")

    def test_an_untracked_source_file_is_a_dirty_tree(self):
        self.write("repo/firmware/sdkconfig.defaults.esp32s3", "CONFIG_X=y\n")
        self.refused("untracked")

    def test_an_old_tag_cannot_name_other_source(self):
        self.git("tag", "v1.2.3")
        self.git("push", "-q", "origin", "v1.2.3")
        self.commit("later")
        self.git("push", "-q")
        self.refused("another commit")

    def test_the_checkout_must_not_move_during_the_build(self):
        self.refused("changed during the build", DURING_BUILD="git commit -q --allow-empty -m other")

    def test_another_signer_is_refused(self):
        self.refused("another key", SIGNER="test-key")

    def test_unreadable_signatures_are_not_equal(self):
        self.refused("", SIGNER="none", LAST_SIGNER="none")


if __name__ == "__main__":
    unittest.main()
