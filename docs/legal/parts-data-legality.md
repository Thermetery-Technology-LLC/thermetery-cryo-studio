# Research Memo — Use of Real HVAC/Refrigeration Part Data in CryoBench (Commercial Simulation Software)

**Status: RESEARCH ONLY — NOT LEGAL ADVICE.** This memo summarizes publicly available statutes, case law,
and terms-of-service documents as of **2026-07-04** (all sources accessed this date). Several sources could
not be fetched directly due to bot-blocking and are flagged. **Consult a licensed IP attorney (US + EU
counsel) before launch.**

---

## 1. US copyright: facts and spec data

**Feist Publications, Inc. v. Rural Telephone Service Co., 499 U.S. 340 (1991)** is controlling. Key
holdings (opinion at [Cornell LII](https://www.law.cornell.edu/supremecourt/text/499/340)):

- Facts are not copyrightable: "No one may claim originality as to facts" because "facts do not owe their
  origin to an act of authorship" (499 U.S. at 351). Copyright requires originality — independent creation
  plus a minimal degree of creativity — as a constitutional matter.
- Compilations of facts get only **"thin" protection** limited to original *selection and arrangement*:
  "a subsequent compiler remains free to use the facts contained in another's publication" so long as the
  selection/arrangement differs (at 352).
- "Sweat of the brow" is expressly rejected — effort alone earns no copyright.

**Application to CryoBench:**

- **Spec values** (displacement, capacity, RLA, envelope limits, AHRI 540 polynomial coefficients)
  transcribed from datasheets into our own database schema = copying unprotected facts. Low copyright risk
  under *Feist*.
- **Part/model numbers** are also non-copyrightable: *Southco, Inc. v. Kanebridge Corp.*, 390 F.3d 276
  (3d Cir. 2004) (en banc) held manufacturer part numbers uncopyrightable — once the numbering system
  exists, numbers are generated "without the slightest element of creativity," and Copyright Office rules
  (37 C.F.R. § 202.1) bar registration of short phrases/numbers
  ([Justia](https://law.justia.com/cases/federal/appellate-courts/F3/390/276/506642/)). Accord *ATC
  Distribution Group v. Whatever It Takes Transmissions & Parts*, 402 F.3d 700 (6th Cir. 2005) — parts
  catalog numbering and classification held mechanical, unoriginal, uncopyrightable
  ([Justia](https://law.justia.com/cases/federal/appellate-courts/F3/402/700/510128/)).
- **Verbatim datasheet PDFs, text, and graphics** are different: the datasheet *as a document* (prose,
  layout, photos, marketing copy) has ordinary copyright. Do not bundle or reproduce PDFs.
- **Performance curves — the nuance:** a plotted curve *as an image* is a graphic work with potentially
  protectable expressive choices (colors, styling, annotation), so copying the manufacturer's chart image
  is riskier than using the data. But the protection is weak: *Ho v. Taflove*, 648 F.3d 489 (7th Cir. 2011)
  held equations and **figures** expressing a scientific model uncopyrightable under the **merger
  doctrine** — where the figure is essentially the only way to express the underlying idea/data, it merges
  with the unprotected content
  ([Justia](https://law.justia.com/cases/federal/appellate-courts/ca7/10-2144/10-2144-2011-06-06-opinion-2011-06-06.html);
  [Stanford Fair Use Center](https://fairuse.stanford.edu/case/ho-v-taflove/)). **Safe practice:** extract
  the underlying data points (or regenerate from published coefficients) and re-plot in CryoBench's own
  visual style; never copy chart images.

## 2. EU: Database Directive 96/9/EC sui generis right (relevant to EU sales)

**Directive 96/9/EC**, Art. 7(1)
([EUR-Lex](https://eur-lex.europa.eu/legal-content/EN/TXT/?uri=celex:31996L0009)): Member States shall
protect a database maker showing "qualitatively and/or quantitatively a substantial investment in either
the obtaining, verification or presentation of the contents" against "extraction and/or re-utilization of
the whole or of a substantial part" of the contents. Art. 7(5) also prohibits "repeated and systematic
extraction and/or re-utilization of insubstantial parts... which conflict with a normal exploitation of
that database." Term: 15 years, renewed by substantial updates (Art. 10).

- **British Horseracing Board v. William Hill, Case C-203/02 (CJEU, 9 Nov. 2004)**
  ([EUR-Lex](https://eur-lex.europa.eu/legal-content/EN/TXT/?uri=celex%3A62002CJ0203)): investment in
  *creating* data does not count — only investment in *obtaining/verifying independently existing*
  materials. Manufacturers' own performance data is data they *created* (via testing — though a court could
  view test-derived measurement as "obtaining"; this is genuinely unsettled). AHRI's directory, by
  contrast, aggregates and *verifies* third-party data — closer to protectable investment.
- **Ryanair v. PR Aviation, Case C-30/14 (CJEU, 15 Jan. 2015)**
  ([EUR-Lex](https://eur-lex.europa.eu/legal-content/EN/TXT/?uri=CELEX:62014CJ0030)): even where a database
  gets *no* copyright or sui generis protection, the owner may still restrict use **by contract** (website
  ToS) — the Directive's user-rights safeguards don't apply to unprotected databases. So EU ToS/clickwrap
  claims survive even where the database right fails.
- **EU Data Act, Reg. 2023/2854, Art. 43**
  ([EUR-Lex](https://eur-lex.europa.eu/eli/reg/2023/2854/oj/eng)): sui generis right does not apply to
  databases of data obtained from/generated by connected products — not directly on point for spec sheets,
  but signals the EU trend against over-claiming database rights on machine/test data.
- Beneficiary limits: the sui generis right accrues to EU/EEA nationals and companies (Directive Art. 11) —
  a US-only entity like AHRI generally cannot assert it in the EU, but **Danfoss, Bitzer, Secop (EU makers)
  could**.

**Implication:** bulk extraction of a substantial part of any single EU maker's database (e.g., scraping
all of Bitzer's software output, or a whole selection-tool dataset) is the high-risk pattern in the EU.
**Manually compiling individual specs from many separately published datasheets** takes only insubstantial
parts from any one database and is the low-risk pattern.

## 3. Trademark: referring to real brands and models

**New Kids on the Block v. News America Publishing, 971 F.2d 302 (9th Cir. 1992)** established the
nominative fair use test ([Harvard](https://cyber.harvard.edu/metaschool/fisher/domain/tmcases/newkids.htm),
[ABA overview](https://www.americanbar.org/groups/intellectual_property_law/publications/landslide/2021-22/march-april/nominative-trademark-use-affirmative-negative-defense-infringement/)).
Three factors: (1) the product is not readily identifiable without the mark; (2) only so much of the mark
is used as reasonably necessary; (3) nothing suggests sponsorship or endorsement. Note a circuit split on
how the test operates (2d Cir., *IIC v. Security University*, 2016 —
[Arnold & Porter](https://www.arnoldporter.com/en/perspectives/publications/2016/11/2016_11_16_second_circuit_expands_split__13324)),
but text-based referential use is broadly defensible.

- **Within the test:** "Copeland ZS21KAE", "Danfoss/Secop NLE" etc. as plain text in part lists — you
  cannot identify the part without the name/number. This is exactly what PCPartPicker and iFixit do at
  scale; **no public lawsuits by manufacturers against either over brand/model listings were found**
  (searched; absence noted, not proven). iFixit's ToS uses the standard disclaimer that "names of actual
  companies and products mentioned on the Site may be the trademarks of their respective owners"
  ([iFixit ToS](https://www.ifixit.com/Info/Terms_of_Use) — quote via search snippet; page fetch was
  blocked, verify manually).
- **Crossing the line:** using **logos** (word marks suffice; logos are more than "reasonably necessary" —
  factor 2); UI presentation implying partnership/endorsement (factor 3); marketing that leads with brand
  names.
- **3D replica trade dress:** product-configuration trade dress requires proof of **non-functionality**
  and secondary meaning — *TrafFix Devices v. Marketing Displays*, 532 U.S. 23 (2001)
  ([Justia](https://supreme.justia.com/cases/federal/us/532/23/)) — so a compressor's functional shape is
  largely fair game, but replicating distinctive non-functional elements (signature color schemes, badge
  placement, terminal-box styling) plus the brand name invites trade dress/endorsement claims.
- **The licensing route exists:** *PC Building Simulator* ships "accurately modelled, fully licensed
  parts" with real logos (NVIDIA, Intel, MSI, AMD, etc.) under brand licensing/endorsement deals, and uses
  **fictional brands** for unlicensed slots
  ([Steam](https://store.steampowered.com/app/621060/PC_Building_Simulator/);
  [Wikipedia](https://en.wikipedia.org/wiki/PC_Building_Simulator)). That is the model for shipping
  logos/branded 3D assets.
- **Best practice:** prominent disclaimer ("All product names, logos, and brands are property of their
  respective owners; used for identification purposes only; no affiliation or endorsement implied"),
  text-only marks, no logos, generic 3D geometry.

## 4. Contract/ToS and scraping risk

- **AHRI Directory** ([terms page](https://www.ahridirectory.org/terms) — **direct fetch blocked (HTTP
  402), quotes from search-index snippets; verify in a browser**): contents "may not be reproduced, copied,
  disseminated, sold, downloaded, **entered into a computer database**... for direct or derivative use,
  except for the user's individual, **non-commercial**, personal and confidential reference," and the
  license excludes "any use of **data mining, scraping, spiders, robots**, or similar data gathering or
  extraction tools." Commercial use requires the paid **AHRI Data Subscription Program**
  ([ahrinet.org](https://www.ahrinet.org/certification/license-ahri-directory-data)). Bulk-scraping AHRI is
  therefore a clear contract violation regardless of copyright status.
- **Copeland website Terms of Use**
  ([copeland.com](https://www.copeland.com/en-us/terms/terms-of-use), fetched): "Our Services are provided
  for your personal information and **non-commercial use**"; materials "may not be copied, reproduced,
  republished... or distributed in any way"; automated systems ("robots," "spiders") prohibited. Yet
  Copeland's selection software openly lets users "**download rating coefficients**"
  ([product page](https://www.copeland.com/en-us/tools-resources/product-selection-software)), and
  Copeland Mobile/Select "export AHRI coefficients"
  ([App Store](https://apps.apple.com/us/app/copeland-mobile/id789715706)). The data is distributed freely;
  the *terms around reuse* are restrictive — a tension to resolve via permission.
- **Danfoss Coolselector2 EULA**: limited, non-exclusive license; proprietary-rights reservation; Danish
  law ([Danfoss download page](https://www.danfoss.com/en-in/service-and-support/downloads/dcs/coolselector-2/);
  full desktop EULA text **not verified** — it is shown at install time).
- **Bitzer** publishes compressor polynomials as **CSV downloads directly from its selection tool**
  ([bitzer.de software page](https://www.bitzer.de/gb/en/tools-archive/software/software/software-versions.jsp));
  EULA text **not verified**. Embraco/Nidec, Secop, Tecumseh tool EULAs: **not verified** (installer-only);
  Secop publishes datasheets with EN 12900 performance data freely ([secop.com](https://www.secop.com/)).
- **CFAA state of play:** *hiQ Labs v. LinkedIn*, 31 F.4th 1180 (9th Cir. 2022)
  ([opinion PDF](https://cdn.ca9.uscourts.gov/datastore/opinions/2022/04/18/17-16783.pdf)) — after
  *Van Buren v. United States* (2021), scraping **publicly accessible** data (no login gate) likely does
  not violate the CFAA ("gates-up" analysis). But hiQ ultimately **lost on breach-of-contract** and settled
  Dec. 2022 with a permanent injunction, data deletion, and a $500k consent judgment
  ([ZwillGen wrap-up](https://www.zwillgen.com/alternative-data/hiq-v-linkedin-wrapped-up-web-scraping-lessons-learned/);
  [Wikipedia](https://en.wikipedia.org/wiki/HiQ_Labs_v._LinkedIn)). Lesson: CFAA is a fading threat for
  public pages; **contract, unfair competition, and (in EU) ToS claims are the live ones** — and
  login-gated tools (AHRI directory accounts, selection-software accounts) re-raise both contract and
  potentially CFAA exposure.
- **Risk ordering:** asking permission < manual transcription from freely published datasheets < automated
  scraping of public pages < scraping behind logins/clickwrap.

## 5. Practical industry paths

- **AHRI Data Subscription Program**: paid packages by product type; signed license agreement; expressly
  "permits the participant to use AHRI Data **in their own tools**"; optional **API add-on** (Unitary,
  Heating) ([licensing page](https://www.ahrinet.org/certification/license-ahri-directory-data);
  [Packages & Fees PDF](https://www.ahrinet.org/system/files/2024-02/Packages%20and%20Fees%20-%20v2.0%2002152024_0.pdf)).
  This is the cleanest bulk-data route for certified-rating data.
- **Danfoss Developer Portal** ([developer.danfoss.com](https://developer.danfoss.com/)) and Partner Portal
  **Product Data Tool** (BMEcat/XML/JSON/SQLite exports; same source that feeds Coolselector2)
  ([partner.danfoss.com](https://partner.danfoss.com/)) — an established third-party data channel; API
  access subject to Danfoss approval.
- **Copeland**: no public compressor-data developer program found; API integrations exist for other product
  lines under **NDA** ([Verdant/Copeland](https://verdant.copeland.com/knowledge-base/api-integrations)).
  Direct outreach recommended.
- **Norm:** manufacturers *want* their coefficient maps inside system-design tools (that is why they export
  AHRI 540 CSVs) — energy-modeling and rack-design software routinely embeds manufacturer polynomials.
  **No reported case of an HVAC manufacturer suing a third party for including spec data was found**
  (flagged: absence of evidence after search, not a guarantee).

## 6. 3D CAD models

- **TraceParts**: users "may only use the data for the purposes of computer-aided design"; may not
  "distribute the data as part of an external service... or post the data on a website" without written
  consent ([TraceParts legal/FAQ](https://info.traceparts.com/pcs/publishing-3d-catalogs/faq/)).
- **GrabCAD**: license is for "non-commercial, internal use"; commercial use requires the original
  designer's explicit permission; GrabCAD "strongly urge[s]" against commercial use of any model bearing a
  company's logo/IP ([GrabCAD terms](https://grabcad.com/terms);
  [help article](https://help.grabcad.com/article/246-how-can-models-be-used-and-shared?locale=en)).
- **CADENAS/3DfindIT (PARTcommunity)** ([terms fetched](https://www.cadenas.de/terms-of-use-3d-cad-models)):
  data "for personal uses only"; "making copies or passing them on to third parties is not permitted";
  building "systematic collections or... a new database" prohibited; **contractual penalty of €20,000 per
  infringement plus €500 per downloaded file**.
- **Conclusion:** downloadable manufacturer/portal CAD is licensed for *designing your own systems*, not
  for **redistribution inside a commercial product**. Ship **generic, self-modeled lookalikes** (no logos,
  no distinctive trade dress) or negotiate asset licenses.

## 7. Risk-ranked summary

| Practice | Risk | Basis | Mitigation |
|---|---|---|---|
| Spec facts hand-compiled from freely published datasheets, own schema | **Low** | *Feist*; *Southco*; *ATC*; EU: insubstantial parts per source | Document per-datasheet provenance; own selection/arrangement; re-derive curves from data |
| Brand names + model numbers, text only, with disclaimer | **Low** | *New Kids* nominative fair use; PCPartPicker/iFixit practice | Prominent non-affiliation disclaimer; no logos; neutral presentation |
| Re-plotted performance curves from extracted data points | **Low–Medium** | *Feist*; *Ho v. Taflove* merger | Own styling/axes; never copy chart images |
| Coefficient maps exported from manufacturer selection tools | **Medium** | Data is factual, but tool EULAs/site ToS restrict commercial reuse (Copeland ToS; *Ryanair* for EU contract claims) | Email manufacturers for written permission — they distribute this data to be used; keep the paper trail |
| Automated scraping of manufacturer sites (public pages) | **Medium–High** | CFAA likely not violated (*hiQ* 2022) but contract/unfair-competition claims live (*hiQ* settlement; *Ryanair*) | Prefer manual compilation or permission; respect robots.txt; never scrape behind logins |
| Scraped AHRI bulk data | **High** | Explicit ToS ban (no scraping, no databases, non-commercial only); EU contract enforceable per *Ryanair* | Use the **AHRI Data Subscription Program** (+ API) instead |
| Verbatim datasheet PDFs bundled in product | **High** | Ordinary copyright in documents/graphics | Link out to manufacturer pages; store only extracted facts |
| Manufacturer logos in UI/marketing | **High** | Exceeds nominative fair use factor 2; endorsement implication | Text marks only, or negotiate brand licenses (PC Building Simulator model) |
| Replica 3D models (branded look) or redistributed portal CAD | **High** | Portal ToS (TraceParts/GrabCAD/CADENAS €20k penalty); trade dress (limited by *TrafFix* functionality) | Generic lookalike geometry, no logos/liveries; or licensed assets |
| Licensed data partnership (AHRI subscription, Danfoss Product Data Tool/API) | **Lowest** | Written license | Budget for fees; watch field-of-use and attribution clauses |

## Unverified items (flagged)

1. **ahridirectory.org/terms exact text** — fetch blocked (HTTP 402/403 on all variants); quotes above are
   from search-index snippets. Verify in a normal browser before relying.
2. **PCPartPicker ToS text** — fetch blocked (403); only the page's existence confirmed.
3. **Installer EULAs** for Copeland Select (desktop), Bitzer Software, Embraco/Nidec, Secop, Tecumseh
   tools — not published on the open web; must be read at install/registration.
4. **PC Building Simulator licensing** — confirmed via Steam marketing copy and Wikipedia; no primary
   developer interview located.
5. **No HVAC manufacturer-vs-third-party spec-data disputes found** — searched, none surfaced; absence of
   results, not confirmation none exist.
6. Whether test-derived manufacturer performance data counts as "created" (unprotected investment) vs
   "obtained" under *BHB* is unsettled at the margins — a point for EU counsel.

**Bottom line (research view):** hand-compiled spec facts + text-only brand references with disclaimers +
self-made generic 3D models is a defensible baseline under *Feist*/*Southco*/*New Kids*; the AHRI Data
Subscription Program and Danfoss's data channels convert the riskiest bulk-data needs into licensed ones;
avoid bundled PDFs, logos, scraped AHRI data, and redistributed CAD. Have an attorney review the final
data-sourcing pipeline and disclaimer language before launch.
