#!/usr/bin/env bash
# Smoke test for the Anthropic ADVISOR TOOL (beta) — the API-level "Fable mentor" pattern:
# a cheaper executor model (Sonnet 5) consults a stronger advisor (Fable 5) mid-generation.
# Docs: https://platform.claude.com/docs/en/agents-and-tools/tool-use/advisor-tool
# Verified 2026-07-04: claude-fable-5 is a valid advisor for every executor tier; Fable
# advisors return `advisor_redacted_result` blocks (guidance visible, raw reasoning redacted).
#
# Usage: ANTHROPIC_API_KEY=sk-ant-... bash scripts/advisor-smoke.sh
# Note: 1P Claude API / Claude Platform on AWS only (not Bedrock/Vertex/Foundry).

set -euo pipefail
: "${ANTHROPIC_API_KEY:?Set ANTHROPIC_API_KEY first (see gh/anthropic console)}"

RESPONSE=$(curl -sS https://api.anthropic.com/v1/messages \
  --header "x-api-key: $ANTHROPIC_API_KEY" \
  --header "anthropic-version: 2023-06-01" \
  --header "anthropic-beta: advisor-tool-2026-03-01" \
  --header "content-type: application/json" \
  --data @- <<'JSON'
{
  "model": "claude-sonnet-5",
  "max_tokens": 4096,
  "tools": [
    { "type": "advisor_20260301", "name": "advisor", "model": "claude-fable-5" }
  ],
  "messages": [
    {
      "role": "user",
      "content": "Consult your advisor before answering. Plan a minimal test matrix (max 6 runs) to validate a two-stage cascade refrigeration simulation (R290 high stage / R507A low stage) against a physical bench, covering: capacity accuracy at -40C, suction-line pressure-drop sensitivity, and charge estimate sanity. Output the matrix as a table with run id, setpoint, measured vs simulated quantity, and pass threshold."
    }
  ]
}
JSON
)

echo "$RESPONSE" | grep -q '"type":"error"' && { echo "API ERROR:"; echo "$RESPONSE"; exit 1; }

echo "--- block types in response ---"
echo "$RESPONSE" | grep -o '"type":"[a-z_]*"' | sort | uniq -c

if echo "$RESPONSE" | grep -q 'advisor_redacted_result\|advisor_tool_result'; then
  echo "PASS: executor consulted the advisor (advisor result block present)."
else
  echo "WARN: no advisor consultation block — executor answered alone (allowed, but rerun with a harder prompt to exercise the advisor)."
fi
