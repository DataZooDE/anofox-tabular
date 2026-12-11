import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from reference import windows
from gliner2.processing.word_splitter import WhitespaceTokenSplitter

class Tokenizer:
    def tokenize(self,word):return [word]
class Processor:
    tokenizer=Tokenizer()
    word_splitter=WhitespaceTokenSplitter()
    def _format_input_with_mapping(self,schema,words):return {'input_ids':[0]*9}
class Model:
    processor=Processor()

def test_all_eight_word_spans_crossing_cuts_are_covered():
    text='a '*80
    chunks=windows(Model(),text,['x'],limit=32,overlap=8)
    assert len(chunks)>1
    for i in range(73):
        start,end=2*i,2*(i+7)+1
        assert any(offset<=start and offset+len(chunk.encode())>=end for offset,chunk in chunks)

def test_long_utf8_offsets_are_original_bytes():
    text=('Müller 📦 Mu\u0308ller '*30)
    chunks=windows(Model(),text,['x'],limit=32,overlap=8)
    for offset,chunk in chunks:
        assert text.encode()[offset:offset+len(chunk.encode())]==chunk.encode()

def test_reserves_all_period_subwords():
    class TwoPiecePeriod(Tokenizer):
        def tokenize(self,word):return ['space','.'] if word=='.' else [word]
    m=Model();m.processor=Processor();m.processor.tokenizer=TwoPiecePeriod()
    chunks=windows(m,'a '*80,['x'],limit=32,overlap=8)
    assert all(len(chunk.split())+9+2<=32 for _,chunk in chunks)
