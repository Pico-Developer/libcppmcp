# Chapter 09 — Rate Limiting

Rate limiting protects your server from being overwhelmed — whether by a runaway
client, a buggy loop, or abuse. `libCppMcp` has a built-in **token-bucket** rate
limiter you can turn on and shape to your needs. It is **off by default**.

In this chapter we cap how often the notes tools can be called.

---

## 1. The token-bucket idea

Picture a bucket that holds tokens. Every request must take one token to
proceed. The bucket refills slowly over time. When it is empty, further requests
are turned away until it refills.

```mermaid
flowchart LR
    Refill["Refill: +N tokens / second"] --> Bucket[("Bucket<br/>capacity = C")]
    Req["Each request"] -->|takes 1 token| Bucket
    Bucket -->|"token available"| Allow["Allowed"]
    Bucket -->|"empty"| Deny["Rejected<br/>(try again later)"]
```

Two numbers define a bucket:

- **capacity** — how many requests can happen in a quick burst;
- **refill_per_second** — how fast the budget comes back. Set it to `0` for a
  fixed one-shot budget that never refills.

A rejected request comes back to the client as an error telling it to slow down.

---

## 2. Turn it on

Rate limiting starts disabled. Enable it and pick a **scope** — what each bucket
counts:

```cpp
CppMcpServer::RateLimitConfig config;
config.enabled = true;
config.scope = CppMcpServer::RateLimitScope::Principal;  // one bucket per caller
server.rateLimiter().setConfig(config);
```

The scope decides who shares a bucket:

```mermaid
flowchart TD
    S{"RateLimitScope"}
    S --> P["Principal<br/>one bucket per authenticated caller<br/>(fairest for multi-user)"]
    S --> M["Method<br/>one bucket per JSON-RPC method"]
    S --> G["Global<br/>one bucket for the whole server"]
```

`Principal` is usually what you want: it means one noisy user cannot use up
everyone else's budget. It pairs naturally with the authenticated principal from
Chapter 08.

---

## 3. Three levels of rules

You can set limits at increasing precision. The most specific matching rule wins.

```mermaid
flowchart TD
    R["A request arrives"] --> O{"Object rule for this<br/>tool/resource name?"}
    O -->|yes| UseO["Use object rule"]
    O -->|no| Me{"Method rule for<br/>this JSON-RPC method?"}
    Me -->|yes| UseM["Use method rule"]
    Me -->|no| D["Use the default rule<br/>(from setConfig)"]
```

**Method rule** — limit every call of a method, e.g. all `tools/call`:

```cpp
CppMcpServer::RateLimitRule tools_call;
tools_call.enabled = true;
tools_call.capacity = 5;             // 5 quick calls
tools_call.refill_per_second = 1.0;  // then 1 more per second
server.rateLimiter().setMethodRule("tools/call", tools_call);
```

**Object rule** — limit one specific tool/resource/prompt by name. The object key
for a tool is its name:

```cpp
CppMcpServer::RateLimitRule delete_rule;
delete_rule.enabled = true;
delete_rule.capacity = 2;            // deleting is sensitive: only 2 at a time
delete_rule.refill_per_second = 0.5;
server.rateLimiter().setObjectRule("tools/call", "delete_note", delete_rule);
```

Now `delete_note` has a tighter limit than other tools, even though both go
through `tools/call`.

---

## 4. Per-object limits straight from a capability

Instead of registering object rules by hand, a Tool, Resource, Prompt, or
Completion provider can carry its **own** limit in its `Params`. When you register
the object, the server installs the rule for you.

```cpp
CppMcpServer::Tool::Params params;
params.name = "delete_note";
params.description = "Delete a note by id.";
// ... input schema ...
CppMcpServer::RateLimitRule rule;
rule.enabled = true;
rule.capacity = 2;
rule.refill_per_second = 0.5;
params.rateLimitRule = rule;   // the object brings its own limit
```

`params.rateLimitRule` is optional — leave it unset (the default) and the object
has no per-object limit, falling back to the method/default rules. This is a
tidy way to keep a sensitive tool's policy next to its definition.

---

## 5. What the object keys are

When you set an object rule, the "object key" depends on the surface:

| Surface | Method | Object key |
| --- | --- | --- |
| Tool | `tools/call` | the tool `name` |
| Prompt | `prompts/get` | the prompt `name` |
| Resource | `resources/read` | the resource `uri` |
| Completion (prompt) | `completion/complete` | `ref/prompt:<name>` |
| Completion (template) | `completion/complete` | `ref/resource:<uri>` |

---

## 6. When to add limits

Rate limiting is usually the **last** thing you configure, once you know which
operations are expensive or sensitive. A good order:

1. Get the server working with no limits.
2. Enable limiting with a sensible default and `Principal` scope.
3. Add a tighter object rule for anything costly or destructive (like
   `delete_note` or `export_notes`).

> **Beginner mistake to avoid:** setting limits so tight that normal use breaks.
> Start generous, watch real usage, then tighten. Remember `capacity` is the
> burst size and `refill_per_second` is the steady rate.

---

## 7. Where we are

Your server is now functionally complete and protected. Everything left is
practical: in
[Chapter 10 — Building, Linking, and Testing](10_building_linking_testing.md) we
compile it, link it into your own project, run it, and test it.
