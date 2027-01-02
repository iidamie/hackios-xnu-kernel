"""Exercise the UFCS capability probe through the production PMIC worker."""
from pathlib import Path
import runpy


root = Path(__file__).resolve().parent
fixture = runpy.run_path(str(root / "test-battery-pmic-state.py"))
cases = fixture["test"].replace("int main(void)", "void sdp_main(void)")
cases += (root / "test-battery-dcp-cases.inc").read_text().replace("int main(void)", "void dcp_main(void)")
ufcs_cases = (root / "test-battery-ufcs-cases.inc").read_text()
for include in ("test-battery-ufcs-initial-cases.inc", "test-battery-ufcs-curve-cases.inc",
                "test-battery-ufcs-protection-cases.inc", "test-battery-ufcs-pump-cases.inc"):
    ufcs_cases = ufcs_cases.replace(f'#include "{include}"', (root / include).read_text())
cases += ufcs_cases
fixture["run_cases"](cases)
