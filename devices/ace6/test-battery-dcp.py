"""Exercise DCP through the production PMIC worker and existing SDP fixture."""
from pathlib import Path
import runpy

fixture = runpy.run_path(str(Path(__file__).with_name("test-battery-pmic-state.py")))
cases = fixture["test"].replace("int main(void)", "static void sdp_main(void)")
cases += Path(__file__).with_name("test-battery-dcp-cases.inc").read_text()
fixture["run_cases"](cases)
