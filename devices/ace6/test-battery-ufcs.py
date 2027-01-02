"""Exercise the UFCS capability probe through the production PMIC worker."""
from pathlib import Path
import runpy


root = Path(__file__).resolve().parent
fixture = runpy.run_path(str(root / "test-battery-pmic-state.py"))
cases = fixture["test"].replace("int main(void)", "void sdp_main(void)")
cases += (root / "test-battery-dcp-cases.inc").read_text().replace("int main(void)", "void dcp_main(void)")
cases += (root / "test-battery-ufcs-cases.inc").read_text().replace(
    '#include "test-battery-ufcs-initial-cases.inc"', (root / "test-battery-ufcs-initial-cases.inc").read_text())
fixture["run_cases"](cases)
