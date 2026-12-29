"""Exercise fixed-voltage QC through the production PMIC worker."""
from pathlib import Path
import runpy

root = Path(__file__).resolve().parent
fixture = runpy.run_path(str(root / "test-battery-pmic-state.py"))
cases = fixture["test"].replace("int main(void)", "void sdp_main(void)")
cases += (root / "test-battery-dcp-cases.inc").read_text().replace("int main(void)", "void dcp_main(void)")
cases += (root / "test-battery-qc2-cases.inc").read_text()
fixture["run_cases"](cases)
