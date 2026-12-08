# Preset format v1

JSON, UTF-8, atomic writes (write temp + rename). Version field mandatory;
loaders must reject unknown versions.

```json
{
  "version": 1,
  "name": "Acid Bass",
  "engine": "virtual_analog",
  "parameters": {
    "2": 0.62,
    "74": 0.74
  }
}
```

- `parameters` keys are the engine's stable numeric parameter IDs (as
  strings), values normalized 0..1 (clamped on load, non-finite rejected).
- Unknown IDs are ignored on apply (forward compatibility).
- Engines may alias ids (e.g. Felucca macros 21..24 alias EDIT params 1..8).
  If a v1 preset contains both sides of an alias with different values, the
  lower, canonical id (the EDIT target) takes precedence: loaders apply
  parameters in descending id order.
- Factory presets ship in `presets/`; user presets live in
  `/var/lib/zero-os/presets/`.
- No continuous SD writes while turning knobs: state is saved on demand
  (explicit save, engine change, power-loss-safe snapshot interval).
