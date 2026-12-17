# skip_all WHY -- sourced by tests that start machines in QEMU: the whole test
# can't run here (no KVM, or a tool is missing). It passes with a "skip" line,
# or fails where C4_NO_SKIP=1: a gate that counts on the test must not take
# "nothing ran" for a pass.
skip_all () {
  if [ "${C4_NO_SKIP:-0}" = 1 ]; then
    echo "  FAIL  not tested, and C4_NO_SKIP=1 says it must be: $*"
    exit 1
  fi
  echo "  skip  $*"
  exit 0
}
