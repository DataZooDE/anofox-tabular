"""Synthetic position/export contracts; never read evaluation fixtures."""
import sys
from pathlib import Path
import pytest
import torch
from transformers import XLMRobertaConfig, XLMRobertaModel
from transformers.models.xlm_roberta.modeling_xlm_roberta import create_position_ids_from_input_ids
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from granite_reference import Graph, PINS

torch.set_num_threads(4)

@pytest.mark.parametrize('length', [2,15,16,17,31,32,33,63,64,65,127,128,129,255,256,257,511,512])
def test_padding_positions_and_dynamic_graph(length):
    ids = torch.full((2,length), 4, dtype=torch.long)
    ids[1,2:] = 1
    positions = create_position_ids_from_input_ids(ids, 1)
    assert positions[0].tolist() == list(range(2,length+2))
    assert positions[1].tolist() == [2,3] + [1]*(length-2)
    torch.manual_seed(7)
    config = XLMRobertaConfig(vocab_size=16, hidden_size=12, num_hidden_layers=1,
                             num_attention_heads=3, intermediate_size=24,
                             max_position_embeddings=514, pad_token_id=1,
                             hidden_dropout_prob=0, attention_probs_dropout_prob=0)
    config._attn_implementation='eager'
    model=XLMRobertaModel(config,add_pooling_layer=False).eval()
    assert model.pooler is None
    with torch.inference_mode():
        out=Graph(model)(ids,ids.ne(1).long(),torch.zeros_like(ids))
        single=model(ids[1:,:2],attention_mask=torch.ones(1,2,dtype=torch.long)).last_hidden_state
    assert torch.allclose(out[1,:2],single[0],atol=1e-6)
    assert torch.isfinite(out).all()

def test_immutable_stock_model_pin():
    assert PINS['revision']=='a9cb5338491faf32b73dd17b714a31821c021bbf'
    assert not any(n.endswith('.py') for n in PINS['files'])
    assert 'trust_remote_code=False' in PINS['implementation']
