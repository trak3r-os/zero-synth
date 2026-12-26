# Preset format v1

JSON, UTF-8, atomic writes (write temp + rename). Version field mandatory;
loaders must reject unknown versions.

```json
{
  "version": 1,
  "name": "Acid Bass",
  "engine": "virtual_analog",
  "category": "BASS",
  "parameters": {
    "2": 0.62,
    "74": 0.74
  }
}
```

- `parameters` keys are the engine's stable numeric parameter IDs (as
  strings), values normalized 0..1 (clamped on load, non-finite rejected).
- `category` is optional: what kind of sound this is. The panel groups its preset
  list by it, in this order: `BASS`, `LEAD`, `PAD`, `KEYS`, `PLUCK`, `BRASS`,
  `STRINGS`, `ORGAN`, `BELL`, `CHORD`, `ARP`, `VOICE`, `DRUM`, `LOOP`, `FX`,
  `REAL` (the realistic simulation of a thing). Case does not matter. A missing
  or unknown word is no error: such a preset is listed after the groups. Earlier
  versions of the loader ignore the key, so the format version stays 1.
- Unknown IDs are ignored on apply (forward compatibility).
- Engines may alias ids (e.g. Felucca macros 21..24 alias EDIT params 1..8).
  If a v1 preset contains both sides of an alias with different values, the
  lower, canonical id (the EDIT target) takes precedence: loaders apply
  parameters in descending id order.
- Factory presets ship in `presets/<engine>/*.json`. User presets, written by
  SAVE on the panel, live in `$STATE_DIRECTORY/presets/<engine>/user_NN.json`
  (`/var/lib/zero-os/presets` under systemd), else `~/.zero-os/presets`; `NN` is
  01 to 99. They contain every parameter of the engine and are listed under
  `USER` after the factory presets.
- The panel lists a file only if its header (version, name, engine) is valid and
  names the engine of its folder. `scanPresetHeader()` reads just that much and
  accepts and rejects the same files as the full parser.
- No continuous SD writes while turning knobs: state is saved on demand
  (explicit save, engine change, power-loss-safe snapshot interval).
