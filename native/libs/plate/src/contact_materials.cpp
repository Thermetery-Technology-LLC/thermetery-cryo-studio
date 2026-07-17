// contact_materials.cpp — E5β TIM/IHS materials table (1:1 port of
// src/engine/plate/contactMaterials.ts). See contact_materials.hpp.
//
// Data literals are byte-mirrored in src/engine/plate/contactMaterials.parity.json (the
// cross-engine gate, plate::contact_materials) — edit BOTH plus the web twin, never one side.
// k decimals are kept as the same literals as the web source so JSON parse / TS / C++ all
// produce the SAME double and the gate compares with exact equality (no tolerance).
#include "cryo/plate/contact_materials.hpp"

namespace cryo::plate {

const std::vector<ContactMaterial>& contactMaterials() {
  static const std::vector<ContactMaterial> table = {
      {
          "dowsil-340",
          "DOWSIL 340 (silicone paste)",
          0.66,
          {
              "https://www.dow.com/en-us/pdp.dowsil-340-heat-sink-compound.01015443z.html",
              "DOWSIL 340 Heat Sink Compound — Technical Data Sheet",
              "2026-07-16",
              "freely published datasheet; fact hand-compiled per Feist (manufacturer claim, "
              "not bench-verified). Class representative for generic zinc-oxide silicone paste.",
              "datasheet",
          },
      },
      {
          "arctic-mx4",
          "ARCTIC MX-4 (paste)",
          8.5,
          {
              "https://www.arctic.de/en/MX-4/",
              "ARCTIC MX-4 — product specification",
              "2026-07-16",
              "freely published datasheet; fact hand-compiled per Feist (manufacturer claim, "
              "not bench-verified; vendor-quoted bulk k for carbon-filled pastes is widely "
              "considered optimistic vs in-situ).",
              "datasheet",
          },
      },
      {
          "tg-kryonaut",
          "Thermal Grizzly Kryonaut (paste)",
          12.5,
          {
              "https://www.thermal-grizzly.com/en/products/kryonaut",
              "Thermal Grizzly Kryonaut — product specification",
              "2026-07-16",
              "freely published datasheet; fact hand-compiled per Feist (manufacturer claim, "
              "not bench-verified; vendor-quoted bulk k for high-k pastes is widely considered "
              "optimistic vs in-situ).",
              "datasheet",
          },
      },
      {
          "tg-conductonaut",
          "Thermal Grizzly Conductonaut (liquid metal)",
          73,
          {
              "https://www.thermal-grizzly.com/en/products/conductonaut",
              "Thermal Grizzly Conductonaut — product specification",
              "2026-07-16",
              "freely published datasheet; fact hand-compiled per Feist (manufacturer claim, "
              "not bench-verified). Ga-In-Sn eutectic class.",
              "datasheet",
          },
      },
      {
          "honeywell-ptm7950",
          "Honeywell PTM7950 (phase-change)",
          8.5,
          {
              "https://electronicmaterials.honeywell.com/ptm7950",
              "Honeywell PTM7950 — phase-change thermal interface material datasheet",
              "2026-07-16",
              "freely published datasheet; fact hand-compiled per Feist (manufacturer claim, "
              "not bench-verified).",
              "datasheet",
          },
      },
      {
          "indium-solder",
          "Indium solder-TIM (reference)",
          86,
          {
              "https://www.indium.com/products/metals/indium/",
              "Indium Corporation — indium metal properties (bulk thermal conductivity)",
              "2026-07-16",
              "bulk-metal physical property, freely published; published values range 81.8–86 "
              "W/m·K across references — the Indium Corporation figure (86) is used and the "
              "spread is recorded here rather than invented precision.",
              "derived",
          },
      },
      {
          "graphite-pad",
          "Graphite pad (through-plane)",
          5,
          {
              "https://www.neograf.com/",
              "Compressible graphite TIM (eGRAF HITHERM class) — through-plane conductivity",
              "2026-07-16",
              "conservative class value: through-plane k of compressible graphite TIM pads is "
              "strongly pressure/thickness-dependent and vendor sheets quote ranges; 5 is a "
              "low-side midpoint chosen deliberately (confidence: low — no single authoritative "
              "number).",
              "estimated",
          },
      },
  };
  return table;
}

IhsSpec defaultIhs() { return {3, 390}; }

const ContactMaterial* contactMaterialById(std::string_view id) {
  for (const ContactMaterial& m : contactMaterials()) {
    if (m.id == id) return &m;
  }
  return nullptr;
}

double contactLayerResistance(const ContactLayer& layer) {
  return (layer.thicknessMm / layer.kWmK) * 1e3;
}

double composeContactResistance(const std::vector<ContactLayer>& layers) {
  double total = 0;
  for (const ContactLayer& layer : layers) total += contactLayerResistance(layer);
  return total;
}

std::optional<ContactStackBreakdown> contactStackBreakdown(const ContactStackInputs& inputs) {
  const ContactMaterial* tim1 = contactMaterialById(inputs.tim1Id);
  if (tim1 == nullptr) return std::nullopt;
  const ContactMaterial* tim2 = inputs.tim2On ? contactMaterialById(inputs.tim2Id) : nullptr;
  if (inputs.tim2On && tim2 == nullptr) return std::nullopt;
  ContactStackBreakdown out;
  const auto push = [&out](const std::string& label, double thicknessMm, double kWmK) {
    out.rows.push_back(
        {label, thicknessMm, kWmK, contactLayerResistance({thicknessMm, kWmK})});
  };
  push("TIM1 — " + tim1->name, inputs.tim1BltMm, tim1->kWmK);
  if (inputs.ihsOn) push("IHS slab", inputs.ihsThicknessMm, inputs.ihsKWmK);
  if (tim2 != nullptr) push("TIM2 — " + tim2->name, inputs.tim2BltMm, tim2->kWmK);
  double total = 0;
  for (const ContactStackRow& row : out.rows) total += row.rKmm2W;
  out.totalKmm2W = total;
  return out;
}

std::optional<ContactStackMeshed> contactStackMeshed(const ContactStackInputs& inputs) {
  const ContactMaterial* tim1 = contactMaterialById(inputs.tim1Id);
  if (tim1 == nullptr) return std::nullopt;
  const ContactMaterial* tim2 = inputs.tim2On ? contactMaterialById(inputs.tim2Id) : nullptr;
  if (inputs.tim2On && tim2 == nullptr) return std::nullopt;
  ContactStackMeshed out;
  out.tim1R = contactLayerResistance({inputs.tim1BltMm, tim1->kWmK});
  out.tim2R = tim2 != nullptr ? contactLayerResistance({inputs.tim2BltMm, tim2->kWmK}) : 0.0;
  out.thicknessMm = inputs.ihsThicknessMm;
  return out;
}

}  // namespace cryo::plate
