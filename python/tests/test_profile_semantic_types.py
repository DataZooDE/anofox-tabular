"""Revision 2 semantic profiling contract using the community decide offline stub.

All customer data is fictional. Blank fields are NULL; identifiers remain VARCHAR.
The real stub assigns all probability to labels[0]; an instrumented distribution
function covers refusals, ties, varying scores and inference call counts.
"""

from collections import Counter
from pathlib import Path

import duckdb
import pytest


CUSTOMERS = Path(__file__).resolve().parents[2] / "test/data/semantic_types/customers_de_en.csv"
DEFAULT_LABELS = [
    "person_name", "company_name", "street_address", "postal_code", "city",
    "country", "product_description", "material_number", "free_text_note", "other",
]
QUESTION = "What kind of data value is this?"
SCHEMA = [
    ("column_name", "VARCHAR"), ("semantic_type", "VARCHAR"),
    ("confidence", "DOUBLE"), ("share", "DOUBLE"),
    ("sampled_count", "BIGINT"), ("method", "VARCHAR"), ("evidence", "STRUCT(examples VARCHAR[], patterns VARCHAR[], validator_shares MAP(VARCHAR, DOUBLE))"),
]
VALIDATORS = {"email": "email", "phone": "phone", "vat_id": "vat_id", "iban": "iban"}
DECIDE_COLUMNS = [
    "company_name", "contact_person", "street_address", "city", "country",
    "service_note", "product_description", "customer_no", "postal_code", "material_number",
]


@pytest.fixture(scope="module")
def tabular_conn(ext_path):
    # Do not let an unavailable build/install turn the requested RED run into skips.
    assert ext_path is not None, "Build anofox_tabular or set ANOFOX_EXT_PATH first"
    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.execute("SET anofox_tab_trace_enabled = false").fetchall()
        con.execute("SET anofox_tab_phonenumber_default_region = 'DE'").fetchall()
        con.execute(
            "CREATE TABLE semantic_customers AS SELECT * FROM "
            "read_csv(?, header := true, all_varchar := true)", [str(CUSTOMERS)],
        ).fetchall()
        assert con.execute("SELECT count(*) FROM semantic_customers").fetchall() == [(60,)]
        yield con


@pytest.fixture(scope="module")
def semantic_conn(ext_path):
    assert ext_path is not None, "Build anofox_tabular or set ANOFOX_EXT_PATH first"
    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.execute("SET anofox_tab_trace_enabled = false").fetchall()
        con.execute("SET anofox_tab_phonenumber_default_region = 'DE'").fetchall()
        # Installation failures must remain visible as setup errors, not false REDs.
        con.execute("INSTALL anofox_decide FROM community").fetchall()
        con.execute("LOAD anofox_decide").fetchall()
        con.execute(
            "CREATE TABLE semantic_customers AS SELECT * FROM "
            "read_csv(?, header := true, all_varchar := true)", [str(CUSTOMERS)],
        ).fetchall()
        yield con


def profile(con, *, columns=None, labels=None, sample_size=100, name="profile_semantic_types", use_decide=True):
    params = [sample_size, use_decide]
    args = ["sample_size := ?", "use_decide := ?"]
    if use_decide:
        args.append("model := 'stub'")
    if columns is not None:
        args.append("columns := ?")
        params.append(columns)
    if labels is not None:
        args.append("labels := ?")
        params.append(labels)
    result = con.execute(f"SELECT * FROM {name}('semantic_customers', {', '.join(args)})", params)
    assert [(col[0], str(col[1])) for col in result.description] == SCHEMA
    rows = result.fetchall()  # DuckDB 2.0 streams: consume all results/errors.
    assert len({row[0] for row in rows}) == len(rows), "Exactly one result per column"
    return {row[0]: dict(zip((col[0] for col in SCHEMA), row)) for row in rows}


@pytest.mark.parametrize("name", ["profile_semantic_types", "anofox_tab_profile_semantic_types"])
def test_validators_without_decide(tabular_conn, name):
    assert tabular_conn.execute(
        "SELECT count(*) FROM duckdb_extensions() WHERE extension_name = 'anofox_decide' AND loaded"
    ).fetchall() == [(0,)]
    rows = profile(tabular_conn, columns=list(VALIDATORS), name=name, use_decide=False)
    assert set(rows) == set(VALIDATORS)
    for column, semantic_type in VALIDATORS.items():
        assert rows[column]["semantic_type"] == semantic_type
        assert rows[column]["method"] == "validator"
        assert rows[column]["share"] == pytest.approx(0.8)
        assert rows[column]["confidence"] == pytest.approx(0.8)
        assert rows[column]["sampled_count"] == 10


def test_full_schema_and_default_labels(semantic_conn):
    rows = profile(semantic_conn)
    assert set(rows) == set(VALIDATORS) | set(DECIDE_COLUMNS)
    for column, row in rows.items():
        assert set(row["evidence"]) == {"examples", "patterns", "validator_shares"}
        assert len(row["evidence"]["examples"]) <= 3
        assert list(row["evidence"]["validator_shares"]) == ["iban", "vat_id", "email", "uuid", "url", "phone"]
        assert 0 <= row["confidence"] <= 1
        assert 0 <= row["share"] <= 1
        quoted = '"' + column.replace('"', '""') + '"'
        distinct_count = semantic_conn.execute(
            f"SELECT count(DISTINCT {quoted}) FROM semantic_customers"
        ).fetchall()[0][0]
        assert row["sampled_count"] == distinct_count
        if column in DECIDE_COLUMNS:
            assert row["method"] == "decide"
            assert row["semantic_type"] == DEFAULT_LABELS[0]
            assert row["share"] == 1.0
        else:
            assert row["method"] == "validator"
            assert row["semantic_type"] == VALIDATORS[column]
            expected_share = 0.8
            assert row["share"] == pytest.approx(expected_share)


@pytest.mark.parametrize("labels", [
    ["company_name", "other"], ["other", "company_name"], ["customer's note"],
])
def test_stub_choice_and_custom_labels(semantic_conn, labels):
    # Check the real provider's behavior explicitly, including label order/quoting.
    choices = semantic_conn.execute(
        "SELECT DISTINCT decide_choice_distribution(service_note, ?, ?, model := 'stub') "
        "FROM semantic_customers WHERE service_note IS NOT NULL", [QUESTION, labels],
    ).fetchall()
    assert choices == [({label: float(i == 0) for i, label in enumerate(labels)},)]
    rows = profile(semantic_conn, columns=DECIDE_COLUMNS, labels=labels)
    assert set(rows) == set(DECIDE_COLUMNS)
    for row in rows.values():
        assert row["method"] == "decide"
        assert row["semantic_type"] == labels[0]
        assert row["share"] == 1.0


@pytest.mark.parametrize("sample_size", [1, 3, 100])
def test_sample_size_caps_distinct_non_null_values(semantic_conn, sample_size):
    rows = profile(semantic_conn, columns=["service_note"], labels=["free_text_note", "other"],
                   sample_size=sample_size)
    assert set(rows) == {"service_note"}
    row = rows["service_note"]
    assert row["sampled_count"] == min(sample_size, 12)
    assert row["semantic_type"] == "free_text_note"
    assert row["method"] == "decide"
    assert row["share"] == 1.0



@pytest.mark.parametrize('column,label', [('postal_code', 'postal_code'), ('material_number', 'material_number')])
def test_numeric_identifiers_reach_decide(semantic_conn, column, label):
    row = profile(semantic_conn, columns=[column], labels=[label, 'other'])[column]
    assert row['method'] == 'decide'
    assert row['semantic_type'] == label
    assert 'numeric_string' in row['evidence']['patterns']


def test_remote_model_bind_guard(semantic_conn):
    previous = semantic_conn.execute("SELECT current_setting('anofox_decide_model')").fetchone()[0]
    try:
        # The stub is local/test; register a real hosted provider without calling it.
        semantic_conn.execute("SELECT decide_register_model('lane-d-hosted', 'typesafe')").fetchall()
        assert semantic_conn.execute(
            "SELECT provider, mode FROM decide_models() WHERE model='lane-d-hosted'"
        ).fetchall() == [('typesafe', 'remote')]
        message = "profile_semantic_types: model 'lane-d-hosted' runs remotely; pass allow_remote := true to send sampled values to it"
        with pytest.raises(duckdb.BinderException) as exc:
            semantic_conn.execute("EXPLAIN SELECT * FROM profile_semantic_types('semantic_customers', model := 'lane-d-hosted')")
        assert message in str(exc.value)
        # EXPLAIN proves opt-in binds without making an inference/network request.
        semantic_conn.execute("EXPLAIN SELECT * FROM profile_semantic_types('semantic_customers', model := 'lane-d-hosted', allow_remote := true)").fetchall()
        semantic_conn.execute("SET anofox_decide_model = 'lane-d-hosted'")
        with pytest.raises(duckdb.BinderException, match='runs remotely'):
            semantic_conn.execute("EXPLAIN SELECT * FROM profile_semantic_types('semantic_customers')")
    finally:
        semantic_conn.execute("SET anofox_decide_model = ?", [previous]).fetchall()
        semantic_conn.execute("SELECT decide_unregister_model('lane-d-hosted')").fetchall()


@pytest.mark.parametrize('predicate', ['false', 'true'])
def test_empty_and_null_columns(semantic_conn, predicate):
    semantic_conn.execute(f'CREATE OR REPLACE TEMP TABLE nothing AS SELECT NULL::VARCHAR AS v WHERE {predicate}')
    result = semantic_conn.execute("SELECT * FROM profile_semantic_types('nothing', model := 'stub')").fetchall()
    assert result[0][:6] == ('v', None, None, 0.0, 0, 'none')
    assert result[0][6]['examples'] == []


def test_temp_and_uncommitted_rows(semantic_conn):
    semantic_conn.execute('BEGIN')
    try:
        semantic_conn.execute("CREATE TEMP TABLE pending AS SELECT 'a@example.test' AS v")
        semantic_conn.execute("INSERT INTO pending VALUES ('b@example.test')")
        semantic_conn.execute("CREATE TABLE pending_regular AS SELECT * FROM pending")
        for table in ['pending', 'pending_regular']:
            assert semantic_conn.execute(f"SELECT semantic_type, sampled_count FROM profile_semantic_types('{table}', model := 'stub')").fetchall() == [('email', 2)]
    finally:
        semantic_conn.execute('ROLLBACK')


def test_deterministic_hash_sampling(semantic_conn):
    previous = semantic_conn.execute("SELECT current_setting('threads')").fetchone()[0]
    try:
        column = 'service_note'
        expected = [r[0] for r in semantic_conn.execute(
            f'SELECT DISTINCT {column} AS value FROM semantic_customers WHERE {column} IS NOT NULL ORDER BY hash(value), value LIMIT 3'
        ).fetchall()]
        for threads in [1, 4]:
            semantic_conn.execute(f'SET threads = {threads}')
            row = profile(semantic_conn, columns=[column], sample_size=3)[column]
            assert row['evidence']['examples'] == expected
        semantic_conn.execute('CREATE OR REPLACE TEMP TABLE reordered AS SELECT service_note FROM semantic_customers ORDER BY service_note DESC')
        reordered = semantic_conn.execute("SELECT evidence.examples FROM profile_semantic_types('reordered', sample_size := 3, model := 'stub')").fetchall()
        assert reordered == [(expected,)]
    finally:
        semantic_conn.execute("SET threads = ?", [previous]).fetchall()


@pytest.fixture
def instrumented(ext_path):
    calls = []
    def distribution(value, question, options, model):
        assert value is not None
        assert question == QUESTION
        assert model == 'stub'
        calls.append(value)
        if value == 'default-labels':
            assert options == DEFAULT_LABELS
            return {label: float(i == 0) for i, label in enumerate(options)}
        if value == 'error':
            raise ValueError('deliberate decide failure')
        if value == 'refusal':
            return None
        probabilities = {'alpha': [0.8, 0.2], 'beta': [0.1, 0.9], 'tie': [0.5, 0.5]}
        return dict(zip(options, probabilities.get(value, [1.0, 0.0])))
    with duckdb.connect(config={'allow_unsigned_extensions': 'true'}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'")
        con.execute('SET anofox_tab_trace_enabled = false')
        # Catalog-compatible offline double: the real stub cannot refuse or vary scores.
        con.execute("CREATE MACRO decide_models() AS TABLE SELECT 'stub' AS model, 'stub' AS provider, 'test' AS mode, true AS is_default")
        con.create_function('decide_choice_distribution', distribution,
                            ['VARCHAR', 'VARCHAR', 'VARCHAR[]', 'VARCHAR'],
                            'MAP(VARCHAR, DOUBLE)', null_handling='special', side_effects=True)
        yield con, calls


def test_distribution_refusals_ties_and_distinct_counts(instrumented):
    con, calls = instrumented
    con.execute("CREATE TEMP TABLE texts AS SELECT unnest(['alpha','beta','beta','beta','tie','refusal',NULL]) AS v")
    row = con.execute("SELECT * FROM profile_semantic_types('texts', labels := ['first', 'second'], model := 'stub')").fetchall()[0]
    assert row[:2] == ('v', 'first')
    assert row[2] == pytest.approx((0.8 + 0.1 + 0.5) / 3)
    assert row[3:6] == (2 / 3, 4, 'decide')
    assert Counter(calls) == Counter(['alpha', 'beta', 'tie', 'refusal'])
    calls.clear()
    con.execute("DELETE FROM texts WHERE v <> 'refusal'")
    row = con.execute("SELECT * FROM profile_semantic_types('texts', labels := ['first', 'second'], model := 'stub')").fetchall()[0]
    assert row[:6] == ('v', None, None, 0.0, 1, 'none')
    assert calls == ['refusal']


def test_only_unsettled_values_call_decide(instrumented):
    con, calls = instrumented
    con.execute("CREATE TEMP TABLE texts AS SELECT * FROM (VALUES ('a@example.test', 'alpha'), ('b@example.test','beta'), ('a@example.test','alpha'), (NULL,NULL)) t(email,note)")
    rows = con.execute("SELECT column_name, semantic_type, method FROM profile_semantic_types('texts', labels := ['first','second'], model := 'stub') ORDER BY column_name").fetchall()
    assert rows == [('email', 'email', 'validator'), ('note', 'first', 'decide')]
    assert Counter(calls) == Counter(['alpha', 'beta'])


def test_runtime_errors_propagate(instrumented):
    con, _ = instrumented
    con.execute("CREATE TEMP TABLE texts AS SELECT 'error' AS v")
    with pytest.raises(duckdb.Error, match='deliberate decide failure'):
        con.execute("SELECT * FROM profile_semantic_types('texts', model := 'stub')").fetchall()


def test_lexical_evidence(tabular_conn):
    tabular_conn.execute("CREATE TEMP TABLE precedence AS SELECT '123456781' AS v, '2026-01-02' AS d")
    rows = tabular_conn.execute("SELECT column_name, semantic_type, method, evidence FROM profile_semantic_types('precedence', use_decide := false) ORDER BY column_name").fetchall()
    # Lexical veto prevents date-shaped values from being typed as phone.
    assert rows[0][1:3] == (None, 'none')
    assert rows[0][3]['patterns'] == ['iso_date']
    # Explicit validators never infer a VAT country from a bare numeric identifier.
    assert rows[1][3]['patterns'] == ['numeric_string']


def test_validator_precedence(tabular_conn):
    previous = tabular_conn.execute("SELECT current_setting('anofox_tab_email_regex_pattern')").fetchone()[0]
    try:
        # Force overlapping validators: a 100% email match must not outrank 80% IBAN/VAT.
        tabular_conn.execute("SET anofox_tab_email_regex_pattern = '.+'").fetchall()
        rows = profile(tabular_conn, columns=['iban', 'vat_id'], use_decide=False)
        for column in rows:
            assert rows[column]['semantic_type'] == column
            assert rows[column]['share'] == pytest.approx(0.8)
            assert rows[column]['evidence']['validator_shares']['email'] == 1.0
    finally:
        tabular_conn.execute("SET anofox_tab_email_regex_pattern = ?", [previous]).fetchall()


def test_default_sample_cap_and_non_varchar(tabular_conn):
    tabular_conn.execute('CREATE TEMP TABLE many_numbers AS SELECT i AS n FROM range(250) t(i)')
    assert tabular_conn.execute("SELECT semantic_type, confidence, share, sampled_count, method FROM profile_semantic_types('many_numbers')").fetchall() == [(None, None, 0.0, 200, 'none')]


def test_missing_decide_is_checked_during_bind(tabular_conn):
    for selection in ['email', 'postal_code']:
        with pytest.raises(duckdb.BinderException, match='profile_semantic_types needs the anofox_decide extension'):
            tabular_conn.execute("EXPLAIN SELECT * FROM profile_semantic_types('semantic_customers', columns := ?)", [[selection]])


def test_exact_default_labels(instrumented):
    con, calls = instrumented
    con.execute("CREATE TEMP TABLE texts AS SELECT 'default-labels' AS v")
    assert con.execute("SELECT semantic_type, confidence, method FROM profile_semantic_types('texts', model := 'stub')").fetchall() == [('person_name', 1.0, 'decide')]
    assert calls == ['default-labels']


@pytest.mark.parametrize('excluded', ['2026-01-02', '1234', '10115', '80331'])
def test_phone_veto_excludes_numerator_and_denominator(tabular_conn, excluded):
    tabular_conn.execute("CREATE OR REPLACE TEMP TABLE phone_veto AS SELECT unnest(['+49 30 55501001', ?]) AS v", [excluded])
    def result():
        return tabular_conn.execute("SELECT semantic_type, method, share, sampled_count, evidence.validator_shares['phone'] FROM profile_semantic_types('phone_veto', use_decide := false)").fetchone()
    assert result() == ('phone', 'validator', 1.0, 2, 1.0)
    tabular_conn.execute("INSERT INTO phone_veto VALUES ('not a phone')")
    assert result() == (None, 'none', 0.0, 3, 0.5)


@pytest.mark.parametrize('values,pattern', [
    (['2026-01-02', '2026-02-03'], 'iso_date'),
    (['10115', '80331'], 'numeric_string'),
    (['1234', '5678'], 'numeric_string'),
])
@pytest.mark.parametrize('use_decide', [False, True])
def test_vetoed_columns_reach_decide_or_none(semantic_conn, values, pattern, use_decide):
    semantic_conn.execute('CREATE OR REPLACE TEMP TABLE vetoed AS SELECT unnest(?) AS v', [values])
    if use_decide:
        row = semantic_conn.execute(
            "SELECT semantic_type, method, share, sampled_count, evidence FROM profile_semantic_types('vetoed', labels := ['other'], model := 'stub', use_decide := true)"
        ).fetchone()
    else:
        row = semantic_conn.execute(
            "SELECT semantic_type, method, share, sampled_count, evidence FROM profile_semantic_types('vetoed', labels := ['other'], use_decide := false)"
        ).fetchone()
    assert row[:4] == (('other', 'decide', 1.0, 2) if use_decide else (None, 'none', 0.0, 2))
    assert row[4]['patterns'] == [pattern]
    assert row[4]['validator_shares']['phone'] == 0.0


def test_postal_codes_fail_plain_de_phone_validation(tabular_conn):
    assert tabular_conn.execute("SELECT phonenumber_is_valid('10115', 'DE'), phonenumber_is_valid('80331', 'DE')").fetchone() == (False, False)


@pytest.mark.parametrize('use_decide', [True, False])
@pytest.mark.parametrize('labels,message', [
    (['a', 'a'], "labels must not contain duplicates ('a')"),
    ([' \t\r\n'], 'labels must not contain NULL or blank entries'),
])
def test_review_labels_bind_errors(semantic_conn, use_decide, labels, message):
    with pytest.raises(duckdb.BinderException) as exc:
        profile(semantic_conn, labels=labels, use_decide=use_decide)
    assert 'profile_semantic_types: ' + message in str(exc.value)


@pytest.mark.parametrize('use_decide', [True, False])
def test_review_empty_columns(tabular_conn, use_decide):
    with pytest.raises(duckdb.BinderException, match='profile_semantic_types: columns must not be empty'):
        profile(tabular_conn, columns=[], use_decide=use_decide)


@pytest.mark.parametrize('model,message', [
    ('review-unknown', "model 'review-unknown' is not in decide_models()"),
    ('', 'model must not be empty'),
])
def test_review_bad_model(semantic_conn, model, message):
    with pytest.raises(duckdb.BinderException) as exc:
        semantic_conn.execute("EXPLAIN SELECT * FROM profile_semantic_types('semantic_customers', model := ?)", [model])
    assert 'profile_semantic_types: ' + message in str(exc.value)


def test_review_missing_model(instrumented):
    con, _ = instrumented
    con.execute("CREATE OR REPLACE MACRO decide_models() AS TABLE SELECT 'stub' AS model, 'stub' AS provider, 'test' AS mode, false AS is_default")
    con.execute("CREATE TEMP TABLE texts AS SELECT 'alpha' AS v")
    with pytest.raises(duckdb.BinderException, match='profile_semantic_types: no decide model selected'):
        con.execute("SELECT * FROM profile_semantic_types('texts')").fetchall()


def test_review_default_fallback(instrumented):
    con, calls = instrumented
    con.execute("CREATE TEMP TABLE texts AS SELECT 'alpha' AS v")
    assert con.execute("SELECT method FROM profile_semantic_types('texts')").fetchall() == [('decide',)]
    assert calls == ['alpha']


@pytest.mark.parametrize('provider,mode', [('custom', 'test'), ('stub', 'remote'), (None, 'local'), ('stub', None)])
def test_review_fail_closed_catalog(instrumented, provider, mode):
    con, calls = instrumented
    con.execute('CREATE TABLE provider_row(provider VARCHAR, mode VARCHAR)')
    con.execute('INSERT INTO provider_row VALUES (?,?)', [provider, mode])
    con.execute("CREATE OR REPLACE MACRO decide_models() AS TABLE SELECT 'stub' AS model, provider, mode, true AS is_default FROM provider_row")
    con.execute("CREATE TEMP TABLE texts AS SELECT 'alpha' AS v")
    with pytest.raises(duckdb.BinderException, match='runs remotely'):
        con.execute("EXPLAIN SELECT * FROM profile_semantic_types('texts', model := 'stub')")
    assert calls == []


@pytest.mark.parametrize('provider', ['typesafe', 'custom'])
def test_review_runtime_model_swap(instrumented, provider):
    con, calls = instrumented
    state = {'provider': 'stub'}
    observations = []
    def provider_at_query(query):
        # Bind-time introspection is a separate metadata SELECT. Keep it safe so
        # re-binding on EXECUTE cannot mask an absent execution-time guard.
        binding = query.startswith('SELECT model, provider, mode, is_default FROM decide_models()')
        observations.append(('bind' if binding else 'execute', state['provider']))
        return 'stub' if binding else state['provider']
    con.create_function('review_provider', provider_at_query, ['VARCHAR'], 'VARCHAR', side_effects=True)
    con.execute("CREATE OR REPLACE MACRO decide_models() AS TABLE SELECT 'stub' AS model, review_provider(current_query()) AS provider, 'test' AS mode, true AS is_default")
    con.execute("CREATE TEMP TABLE texts AS SELECT 'alpha' AS v")
    con.execute("PREPARE review_swap AS SELECT * FROM profile_semantic_types('texts', model := 'stub')")
    state['provider'] = provider  # No catalog invalidation, no outbound provider.
    with pytest.raises(duckdb.Error, match="profile_semantic_types: decide model is missing or remote"):
        con.execute('EXECUTE review_swap').fetchall()
    assert calls == [], 'The distribution function must not run before the guard'
    assert ('execute', provider) in observations


def test_review_real_prepared_model_swap(semantic_conn):
    semantic_conn.execute("SELECT decide_register_model('review-swap', 'stub')").fetchall()
    try:
        semantic_conn.execute("PREPARE review_real_swap AS SELECT * FROM profile_semantic_types('semantic_customers', columns := ['service_note'], model := 'review-swap')")
        semantic_conn.execute("SELECT decide_unregister_model('review-swap')").fetchall()
        semantic_conn.execute("SELECT decide_register_model('review-swap', 'typesafe')").fetchall()
        with pytest.raises(duckdb.Error, match="profile_semantic_types: model 'review-swap' runs remotely"):
            semantic_conn.execute('EXECUTE review_real_swap').fetchall()
    finally:
        semantic_conn.execute("SELECT decide_unregister_model('review-swap')").fetchall()


def test_review_collated_sampling(instrumented):
    con, calls = instrumented
    outputs = []
    for values in [['Alpha', 'alpha', 'Beta'], ['Beta', 'alpha', 'Alpha']]:
        con.execute('CREATE OR REPLACE TEMP TABLE texts (value VARCHAR COLLATE NOCASE)')
        con.executemany('INSERT INTO texts VALUES (?)', [(v,) for v in values])
        calls.clear()
        outputs.append(con.execute("SELECT * FROM profile_semantic_types('texts', model := 'stub')").fetchall())
        assert Counter(calls) == Counter(values)
        assert outputs[-1][0][4] == 3
    assert outputs[0] == outputs[1]


def test_review_hostile_identifiers(semantic_conn):
    name = 'we"ird\'.t; --'
    columns = ['value', '__raw', 'col"\'; DROP TABLE sentinel; --']
    quote = lambda s: '"' + s.replace('"', '""') + '"'
    semantic_conn.execute('CREATE TEMP TABLE sentinel AS SELECT 1 AS n')
    semantic_conn.execute(f'CREATE TEMP TABLE {quote(name)} ({", ".join(quote(c) + " VARCHAR" for c in columns)})')
    semantic_conn.execute(f'INSERT INTO {quote(name)} VALUES (?,?,?)', ['alpha', 'beta', 'gamma'])
    label = "other'); DROP TABLE sentinel; --"
    result = semantic_conn.execute("SELECT column_name, semantic_type, sampled_count, evidence.examples FROM profile_semantic_types(?, columns := ?, labels := ?, model := 'stub')", [quote(name), columns, [label]]).fetchall()
    assert result == [(c, label, 1, [value]) for c, value in zip(columns, ['alpha', 'beta', 'gamma'])]
    assert semantic_conn.execute('SELECT * FROM sentinel').fetchall() == [(1,)]


@pytest.mark.parametrize('helper', [test_remote_model_bind_guard, test_deterministic_hash_sampling])
def test_review_fixture_isolation(ext_path, helper):
    # Exercise each helper in a fresh fixture, independent of suite order, and
    # compare its persistent session/registry state before and after the call.
    fixture = semantic_conn.__wrapped__(ext_path)
    con = next(fixture)
    def snapshot():
        return (con.execute("SELECT current_setting('threads'), current_setting('anofox_decide_model')").fetchall(),
                con.execute('SELECT model, provider FROM decide_models() ORDER BY model').fetchall())
    try:
        before = snapshot()
        helper(con)
        assert snapshot() == before
    finally:
        fixture.close()


def test_review_missing_decide_hint(tabular_conn):
    with pytest.raises(duckdb.BinderException, match='use_decide := false'):
        tabular_conn.execute("EXPLAIN SELECT * FROM profile_semantic_types('semantic_customers')")
