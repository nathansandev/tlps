# Go Layered Parser Handoff Evidence

Status: fixture-contract evidence established; independent legacy differential
parity is unproven.

## What was compared

The authoritative test in `go/tests/spec/runner_test.go` invokes the public
`tlps.ParseWithLimits` seam. That seam is the single production parse path and
routes through `resolvePipeline`. For every discovered fixture in `valid`,
`invalid`, `canonical`, and `limits`, `go/tests/spec/runner.go` compares the
layered result with the checked-in contract:

- `.expected.values` through the normal document/schema/value projection;
- `.expected.error` category and source position;
- `.expected.output` byte output plus canonical reparsing for canonical cases;
- `.limits` parsing and the resulting limit behavior.

The root layered tests also assert representative source-grounded diagnostics,
published-record ownership, source order, references, and inferred versus
explicit struct-field metadata.

## What cannot be claimed

The deleted single-pass decoder is not an independent parser in this tree.
`ParseWithLimits` and the layered helper are therefore not differential
implementations, and a self-comparison would be vacuous. No pre-deletion test
run or zero-diff legacy comparison was retained in the available evidence.
This record does not claim either one.

## Remaining blocker

Historical legacy-versus-layered differential parity remains unproven. The
checked-in fixture contract is the current authoritative evidence, but it does
not establish a comparison against the deleted implementation. A coordinator
must either supply an independently captured legacy result or record an
explicit acceptance of this evidence limitation before claiming historical
differential parity.

Last reviewed: 2026-09-20
