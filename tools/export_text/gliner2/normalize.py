"""Fail-closed specializations for the pinned 12-layer DeBERTa self-attention."""
import copy
import hashlib
import json
from pathlib import Path
import onnx
from onnx import helper as h, TensorProto as T, numpy_helper

def topology_digest(proto):
    # Full topology, attributes and constants; weights are separately SHA pinned.
    # Ignore tensor payloads of trained initializers only (1.2 GB).
    data = b''.join(n.SerializeToString(deterministic=True) for n in proto.graph.node)
    return hashlib.sha256(data).hexdigest()

def normalize(proto):
    expected = json.loads(Path(__file__).with_name('architecture.json').read_text())
    if topology_digest(proto) != expected['topology_sha256']:
        raise ValueError('Unrecognized GLiNER2 export topology: refuse If/Tile specialization')
    producers = {o:n for n in proto.graph.node for o in n.output}
    nodes, changes = [], []
    def require(ok, message):
        if not ok: raise ValueError(message)
    def constant(name):
        node = producers[name]
        require(node.op_type == 'Constant', 'expected constant')
        return numpy_helper.to_array(next(a.t for a in node.attribute if a.name == 'value')).tolist()
    for n in proto.graph.node:
        if n.op_type == 'If':
            branch = next(a.g for a in n.attribute if a.name == 'else_branch')
            require(len(branch.node) == 1 and branch.node[0].op_type == 'Identity', 'unexpected If branch')
            require('/encoder/encoder/layer.' in branch.node[0].input[0], 'unexpected If source')
            cast = producers[n.input[0]]
            require(cast.op_type == 'Cast', 'expected boolean cast')
            negation = producers[cast.input[0]]
            require(negation.op_type == 'Not', 'expected unequal Q/K condition')
            equal = producers[negation.input[0]]
            require(equal.op_type == 'Equal', 'expected Q/K equality')
            for x in equal.input:
                squeeze = producers[x]
                require(squeeze.op_type == 'Squeeze', 'expected sequence dimension squeeze')
                sl = producers[squeeze.input[0]]
                require(sl.op_type == 'Slice' and constant(sl.input[1]) == [-2] and constant(sl.input[2]) == [-1], 'expected Q/K sequence dimension')
                require(producers[sl.input[0]].op_type == 'Shape', 'expected Q/K shape')
            nodes.append(h.make_node('Identity', [branch.node[0].input[0]], list(n.output), name=n.name+'_equal_qk'))
            changes.append('If')
        elif n.op_type == 'Tile':
            require('/encoder/encoder/layer.' in n.name, 'unexpected Tile location')
            x, rep = n.input
            repeats = producers[rep]
            require(repeats.op_type == 'Concat' and len(repeats.input) == 3, 'expected [batch,1,1] repeats')
            require(constant(repeats.input[1]) == [1] and constant(repeats.input[2]) == [1], 'Tile repeats non-batch axes')
            base = n.name.replace('/', '_')
            nodes.extend([
                h.make_node('Constant', [], [base+'_zero'], value=h.make_tensor(base+'_zero',T.INT64,[1],[0])),
                h.make_node('Unsqueeze',[x,base+'_zero'],[base+'_x4']),
                h.make_node('Shape',[x],[base+'_shape']),
                h.make_node('Gather',[rep,base+'_zero'],[base+'_batch'],axis=0),
                h.make_node('Concat',[base+'_batch',base+'_shape'],[base+'_expanded_shape'],axis=0),
                h.make_node('Expand',[base+'_x4',base+'_expanded_shape'],[base+'_expanded']),
                h.make_node('Mul',[base+'_shape',rep],[base+'_outshape']),
                h.make_node('Reshape',[base+'_expanded',base+'_outshape'],list(n.output))])
            changes.append('Tile')
        else:
            nodes.append(n)
    require(changes.count('If') == 12 and changes.count('Tile') == 24, 'expected exactly 12 If and 24 Tile rewrites')
    del proto.graph.node[:]
    proto.graph.node.extend(nodes)
    onnx.checker.check_model(proto)
    return proto
