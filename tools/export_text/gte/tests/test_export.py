"""Synthetic contracts; never read evaluation fixtures."""
import sys
from pathlib import Path
import pytest
import torch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from gte_reference import RotationTables


@pytest.mark.parametrize('length', [2, 7, 16, 17, 32, 33, 64, 65, 128, 129, 256, 257, 512])
def test_ntk_rotation_uses_scaled_frequencies_at_every_length(length):
    dim, factor, theta = 64, 8.0, 20000.0
    inv = 1 / ((theta * factor) ** (torch.arange(0, dim, 2).float() / dim))
    inv /= factor ** (2 / dim)
    positions = torch.arange(512).float()
    phase = torch.outer(positions, inv).repeat(1, 2)
    tables = RotationTables(phase.cos(), phase.sin())
    cos, sin = tables(torch.zeros(2, length, dtype=torch.int64))
    assert cos.shape == (1, length, 1, dim)
    assert torch.equal(cos[0, :, 0], phase[:length].cos())
    assert torch.equal(sin[0, :, 0], phase[:length].sin())
