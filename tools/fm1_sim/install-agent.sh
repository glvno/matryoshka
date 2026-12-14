#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Install the naive-owner agent (fm1-naive-owner.md, its attentive parts) into ~/.claude/agents/, pointed at this
# checkout's server.py. Claude Code reads it when an agent starts; run again after moving the checkout.
set -e
cd "$(dirname "$0")/../.."
mkdir -p "$HOME/.claude/agents"
{ perl -0pe "s|REPO/|$(pwd)/|g; s|<!-- bounded -->.*?<!-- /bounded -->\n?||gs; s#<!-- /?(manual|attentive) -->##g" tools/fm1_sim/fm1-naive-owner.md
  printf '\n\n---\n\n'; cat build/fm1_sim/manual.md; } \
    > "$HOME/.claude/agents/fm1-naive-owner.md"   # (with the printed controls sheet: build.sh makes it)
echo "installed: $HOME/.claude/agents/fm1-naive-owner.md -> $(pwd)/tools/fm1_sim/server.py"
