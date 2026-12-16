"""Make the unchanged portable rule tests import their adjacent module."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parents[1]))
