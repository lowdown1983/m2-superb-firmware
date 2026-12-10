# M2/SuperB Hardware Knowledge Pack

Single source of truth for Macchina M2 (SAM3X8E) + SuperB (ESP32-WROOM-32D)
hardware facts: pin mappings, resource conflicts, ownership invariants,
constraints, and open gaps. Built fresh from primary sources on 2026-10-05 —
no prior truth specs or agent reports were trusted.

**Success criterion:** a local LLM given this pack writes correct M2/SuperB
pin-level code without hallucinating pin assignments or hardware facts.

## What's new

**v1.5.75 (2026-12-09)** — BR16F84-1.07 OBD II Interface Chip datasheet extraction filing:

- 35 new API entries in a new component 'BR16F84-1.07 OBD II interface chip (SECONDARY-VENDOR)' (API 1300 → 1335; RAG 2234 → 2270 chunks; 61 → 62 components): scope, electrical/clock, host serial link, control byte/connect/protocol select, ISO 14230 fast-init support, bus contention, SAE response form, one-frame buffer, two absence findings (no VPW/PWM rates or symbol times; no K-line baud rate), ISO 9141-2 request/response, vehicle cable, LM339/7805 interface, PWM/VPW/ISO transceiver schematics, chip pins, protocol exception, layout, DOS host software. CONFIRMED notes on 5 existing entries (KWP2000 FAST_INIT B-19; J1850 frame B-21; slow-init B-25/B-29; UDSonK-Line S3Server B-26; OBD DLC pins B-31–B-34). New catalog source S-BR16F84-107.
- The M2 does not use this chip; value is corroboration of PWM/VPW/ISO 9141-2 bus behaviour only. Two rows HELD, not filed: B-45 (IC1 pins 6–13 wire bundle untraceable at 300 DPI) and B-46 (schematic serial corner vs text table inconsistency). DO-NOT-CONFLATE: the chip's 55 ms ISO silence timeout numerically equals the filed P3min default 55 ms but is a different quantity. No value in this datasheet contradicts a filed pack entry. All values SECONDARY-VENDOR only. Reviewer verdict PASS WITH FIXES, fixed before commit (1 P1, 1 P2, 4 P3 — P1-1, P2-1 and P3-1–P3-4 fixed). P1-1 corrects draft row B-24 (draft's 'EOF/IFS 280 µs' → EOF 280 µs, IFS 300 µs per the filed VPW entry; draft itself left read-only). No firmware changed.

**v1.5.74 (2026-12-09)** — ISO 11898-1:2024 official-text hold-closure extraction filing:

- 1 new API entry in the 'CAN XL and CAN FD light / ISO 11898-1:2024' component (API 1299 → 1300; RAG 2233 → 2234 chunks; 61 components): oscillator-tolerance formulas (3)–(8), §7.3.6, with CC/FD/XL applicability. UPDATE notes on 6 existing entries (X-28 §7.3.3 cite placement; X-35 citation correction; X-36 Formula (9) depth n; F-15 (A.3)–(A.5); 2015 Bosch oscillator-tolerance entry; retransmission entry §6.5.3 counter). Catalog source S-ISO-11898-1-2024 upgraded to official text held locally as BS ISO 11898-1:2024 PDF (was web full text only for v1.5.61).
- ALL FOUR v1.5.61 holds CLOSE: H-01 formulas (3)–(8) §7.3.6 (applicability (3)+(4) CC, (3)–(7) FD, (3)+(4)+(8) XL; formula (8) is the only genuinely new formula); H-02 formulas (A.3)–(A.5) Annex A.3.2.2.2; H-03 Formula (9) §7.5.3.3 (n > 200 ns / tq,min; e.g. tq,min 6.25 ns → n ≥ 33); H-04 Figure 2 (§5.2) closes as descriptive — no filed value depends on it. One citation-only correction (draft row 78): official §7.5.1 prints tsymbolNom as "ISO 11898-2:2024, Table 12", not "Annex A Table A.15" as the filed X-35 entry previously stated (reviewer fix P2-1, v1.5.61); the body cite is now corrected in place; values unchanged; whether the standard's own "Table 12" is a slip stays open for the 11898-2 filing (i.e. the values live in 11898-2 Annex A Table A.15, not in any 11898-2 Table 12). 65 VERIFIED-UNCHANGED rows checked against the official text with no value contradicted. U-08 §6.5.3 corroborated against the official text (closed by v1.5.61 reviewer P3-1 from the web render). Reviewer verdict PASS WITH FIXES, fixed before commit (0 P1, 4 P2, 2 P3 — P2-1–P2-4 and P3-1 fixed; P3-2 recorded, no fix). No firmware changed.

**v1.5.73 (2026-12-09)** — ISO 14230-2:2016 full-text follow-up extraction filing:

- 1 new API entry in the 'KWP2000 data link layer (ISO 14230-2:2016)' component (API 1298 → 1299; RAG 2233 → 2233 chunks; 61 components): §10.1 UART interrupt measurement (DL_Data.con / DL_DataFB.ind / DL_Data.ind at end of valid stop-bit sampling). UPDATE notes on 19 existing entries (14 KWP2000, 4 J1850 + K-line, 1 quirk): §10.3/§10.4 figure keys, §11 conditional-byte footnotes and negative StartCommunication, §12 dead time, §13.2/§13.3 minima and functional repeats, §7.5.6 timer names, key-byte 8F₁₆ example, TA/SA optional, three-protocol rule, W1–W5 Table 2 descriptions, Table 5 fast-init timing, 260-byte longest message. Catalog source S-ISO-14230-2-2016 upgraded to full text held locally (was preview-only for v1.5.57).
- THREE CORRECTIONS filed explicitly: (a) Table 18 (Extended timing set) EXISTS — the v1.5.57 'no extended set' claim is withdrawn (P2max default 1000 ms, ceiling still the Table 19 calculation); (b) Table 17 is defaults + lower limits + resolutions, so 'P2 minimum 25 ms' is the DEFAULT and the floor is 0; (c) no P4Sender_max field in Tables 27/28 — the claimed 2016-vs-DIS delta does not exist and is withdrawn. Also filed: 'Lightning' (not 'lighting') in Table B.1; Annex C Table C.1 cell values in full. H-01 CLOSED (Table 5: TiniL 25 ± 1 ms, TWuP 50 ± 1 ms); H-02 carried open as H-F2 (no Annex D in this edition); new hold H-F1 (Table 18 headers misprinted; values read under Table 17's header scheme). Firmware note, no firmware change: p2Max = 50 is now the standard Normal-set P2max DEFAULT. Reviewer verdict PASS WITH FIXES, fixed before commit (3 P2, 4 P3 — all fixed; P3-4 record-only, no fix needed). No firmware changed.

**v1.5.72 (2026-12-09)** — ISO 17987-2:2025 transport protocol and network layer services delta extraction filing:

- 5 new API entries in the 'LIN protocol research' component (API 1293 → 1298; RAG 2228 → 2233 chunks; 61 components): scope/conventions/normative references/bibliography (§1, §2, §4 — ISO/IEC 7498-1 newly normative, Bibliography gains ISO 15765-2), symbols/abbreviations (§3.2/§3.3 — CRF/RRF replace MRF/SRF, new kbps entry), LIN node capability language (§10 NCL), clause renumbering map (§6.4/§8/§11/§12 systematic moves, anomalous 12.3.3.4–6 and 12.3.5.1–2 numbers filed as printed), LDF node attributes for ISO 17987:2025 / SAE J2602:2021 responder nodes (§12.3.4.3 — eight new properties incl. bitrate, support_sid, max_message_length, N_Cs_timeout, response_tolerance, wakeup_time, poweron_time, sends_wake_up_signal; LSM example node on the new set). New catalog source S-ISO-17987-2-2025. UPDATE notes on 28 existing entries (2 NEW rows N-01/N-02, 22 CHANGED C-01–C-22, 24 UNCHANGED U-01–U-24).
- Closes the Part 2 edition gap opened by v1.5.71 (Part 3:2025 normatively cites ISO 17987-2:2025). CORRECTION (reviewer P1-1, verified by visual render of the held 2016 Table 12, std p. 21): the Timeout/Performance columns were inverted since v1.5.54 — the 1,000 ms figures are TIMEOUT values (N_As 1,000 ms, N_Cr 1,000 ms), not performance requirements; corrected in place in the timing entry and the LDF/NCF entries. Other corrections filed: N_TIMEOUT_Cr issued on the receiver side (2016 'sender side' slip); Table 19 D2 = 78₁₆ (closes the 2016 D2 = 7F₁₆ anomaly); §7.6.3 error-handling rewrite with six new bullets; §6.4.2.2 new functional-request rule. H-01/H-02/H-04/H-05/H-06 carried open; no new gaps. All values VERIFIED-against-ISO-17987-2:2025 only. Reviewer verdict FAIL, fixed before commit (1 P1, 1 P2, 4 P3 — all fixed). No firmware changed.

**v1.5.71 (2026-12-09)** — ISO 17987-3:2025 protocol specification delta extraction filing:

- 6 new API entries in the 'LIN protocol research' component (API 1287 → 1293; RAG 2220 → 2228 chunks; 61 components): scope/edition/normative references (D-01/D-02, T-03 re-points), §3 terms block (D-03, 35 terms), §5.4 task behaviour model (U-11, added by reviewer fix), Annex D procedure C / LSM (D-10, 4 s deadline), Annex E procedure D / BSM (D-11), Annex F procedure E / BDM (D-12). New catalog source S-ISO-17987-3-2025. UPDATE notes on 34 existing entries (remaining NEW rows D-04–D-09, all 12 CHANGED rows D-02/C-01–C-11, UNCHANGED confirmations, terminology T-01–T-03).
- Closes the v1.5.66 Part 3 edition gap; opens a Part 2 edition gap (Part 3:2025 normatively cites ISO 17987-2:2025; a 17987-2:2025 full text is HELD, not yet extracted — the gap closes only when it is filed). New holds H-05 (Table C.4 reserved range "03₁₆–F0₁₆") and H-06 (Procedure C Finish PCI 05₁₆), both filed as printed with no inferred fix. H-01/H-02/H-04 carried open. Corrections filed: ID 2₁₀ mandatory-supported; 0x01 "Extra Wire Daisy Chain" (not "Extra Wide"); no 0x04 method exists; 0xF2 is now defined procedure E; 0x3E/0x3F both reserved for future protocol enhancements. All values VERIFIED-against-ISO-17987-3:2025 only. Reviewer verdict PASS WITH FIXES (1 P1, 2 P2, 7 P3 — all fixed before commit). No firmware changed.

**v1.5.70 (2026-12-09)** — ISO 17987-7:2025 EPL conformance test specification extraction filing:

- 4 new API entries in the 'LIN protocol research' component (API 1283 → 1287; RAG 2216 → 2220 chunks; 61 components): scope/edition/annex map (§4.1), Annex A procedure C / LSM test plan ([EPL-CT A.1]–[EPL-CT A.12]), Annex B procedure D / BSM test plan ([EPL-CT B.1]–[EPL-CT B.6], Tables B.4–B.7 held unreadable), Annex C procedure E / BDM test plan ([EPL-CT C.1]–[EPL-CT C.4]). New catalog source S-ISO-17987-7-2025. UPDATE notes on the 24 V AC entry (U-01 "10,417 kbit/s" corroboration), series-map entry, Annex D entry, and H-04 gap string.
- P3-2 SETTLED: the v1.5.66 "closable by ISO 17987-6" pointer was wrong — ISO 17987-7 is the EPL conformance test spec (§4.1 + cover title); the Annex D entry is corrected in place. H-01 (Table D.2 Params 105/106 units) stays OPEN — ISO 17987-7 was checked and does not state them; now needs a corrigendum or another source. A.1 "procedure E (LSM)" slip recorded verbatim, annex filed as procedure C. All values VERIFIED-against-ISO-17987-7:2025 only. Reviewer verdict PASS WITH FIXES (1 P1, 2 P2, 0 P3 — all fixed before commit). No firmware changed.

**v1.5.69 (2026-12-09)** — ISO 14229-2:2021 Clause 9 remainder extraction filing:

- 8 new API entries in the 'ISO-TP + UDS essentials' component (API 1275 → 1283; RAG 2208 → 2216 chunks; 61 components): REQ 5.9/5.10 tP_Client start/stop definitions (§9.1.2), REQ 5.12–5.16 error detection/flagging/pass rules (§9.1.2, SOM and no-SOM pairs), REQ 5.19 server-side new-request rule with manufacturer exception (§9.2, e.g. EcuReset). UPDATE notes on the N-02 and N-13 sequence-form entries pointing at the new normative definitions. No numeric values filed — the named timer parameters were already filed. The documented Clause 9 remainder from v1.5.56 is now CLOSED; H-01/H-02 stay open (figure-key 'tP_Client_Max' loose naming; Fig. 19 caption '(tP3_Client_Phys)' slip — closable only by official text or an erratum). All values VERIFIED-against-ISO-14229-2:2021 (text layer) only. Reviewer verdict PASS WITH FIXES (0 P1, 0 P2, 2 P3 — P3-1, P3-2 fixed before commit). No firmware changed.

**v1.5.68 (2026-12-09)** — ISO 11898-2:2024 twake / Figure A.17 / Table A.6 follow-up filing:

- 0 new API entries (API 1275 → 1275; RAG 2208 → 2208 chunks; 61 components): twake filed on the Table A.16 wake-up entry (Clause 5 Table 20: 800,0–10000,0 µs, condition "Optional timer"), closing the twake exception left open in the v1.5.65 H-06 closure note; Figure A.17 filed as a descriptive note on the §A.3.4 entry (no numeric values, no new entry), closing the v1.5.65 reviewer P3-5 draft gap as no-row-needed; Table A.6 condition directly confirmed from the alternate save of the same 2024 text. R-06, B-22 and H-01 stay open (verbatim corroboration only). No new catalog source; alternate save recorded on S-ISO-11898-2-2024. All values VERIFIED-against-ISO-11898-2:2024 (alternate save, visually transcribed) only; the 2024 edition is superseded by 2026. Reviewer verdict PASS WITH FIXES (0 P1, 1 P2, 4 P3 — P2-1, P3-1–P3-4 fixed before commit). No firmware changed.

**v1.5.67 (2026-12-09)** — ISO 15765-2:2024 delta extraction filing:

- 4 new API entries in the 'ISO-TP + UDS essentials' component alongside the filed 2016 entries (API 1271 → 1275; RAG 2205 → 2208 chunks; 61 components): Clause 7 T_Data ASP interface (services, Figure 3, Table 3, §7.3 data types), §8.4 Table 5 T_Data→TL_Data mapping (DiagExtAddr/RDiagMixAddr), ComParam symbol vocabulary (29 C_TL_*/t_TL_* symbols), ISO 15765 series map / Figure 1 (ISO 15765-5 named only, no content filed). New catalog source S-ISO-15765-2-2024. UPDATE/CONFIRMED v1.5.67 notes on 25 existing entries (23 API + 2 quirks; 6 NEW rows as notes, D-65/D-69 confirmations of 2016 rules, 30 CHANGED, 49 UNCHANGED).
- Systematic rename N_* → TL_*/NL_*/C_TL_*/t_TL_* recorded as the 2024 vocabulary alongside the filed 2016 names (no firmware identifier renamed; 2016 baseline not rewritten). All numeric values verified unchanged vs 2016; all 7 draft HOLDs closed by a 200–400 DPI re-render pass. D-15 open: the 2016 §6.3 BRS statement is absent from the 2024 text as rendered (dropped vs moved unverified). Eight as-printed anomalies filed verbatim with notes. Gaps closed: the 2024 preview-only gap and the 2024-timing-values-unverified item. All values VERIFIED-against-ISO-15765-2:2024 only. Reviewer verdict FAIL, fixed before commit (P1-1, P2-1–P2-5, P3-1–P3-3 fixed; P3-4 (chunk churn expected: 118 chunks changed, all inside the ISO-TP component, 99 changed only in evidence) recorded, no action). No firmware changed.

**v1.5.66 (2026-12-08)** — ISO 17987-4:2025 LIN electrical physical layer delta extraction filing:

- 3 new API entries in the 'LIN protocol research' component alongside the filed 2016 entries (API 1268 → 1271; RAG 2202 → 2205 chunks; 61 components): Annex B procedure C / LSM (Params 49–51: V_LIN(dom) 1.4/2 V, R_ON 1/2 Ω, t_pd_switch 500 µs; Tables B.2/B.3 GND-shift cost per added responder), Annex C procedure D / BSM (Table C.1: R_SHUNT ≤ 1.25 Ω, I_PU,AA,PRE/SEL, I_TH ≤ 2.1 mA; Figure C.2 detection flow; Tables C.3–C.6 timing windows and GND-shift cost), Annex D procedure E / BDM (Params 101–112: R_SHUNT_BDM 150/200/250 mΩ, I_SHUNT_pos 2–5 mA, F_TOL_SYNCH_BDM ±0.5 %, TX delays 10/18 µs, GND shift 11.25 %). New catalog source S-ISO-17987-4-2025. UPDATE v1.5.66 notes on 29 existing entries (18 NEW rows N-01–N-09, N-31–N-39; 11 CHANGED rows T-01–T-04, C-01–C-07; 15 UNCHANGED rows U-01–U-15).
- Terminology rename master/slave → commander/responder applied to the filed 2016 entries (literal identifiers protected; values unchanged on terminology rows). CORRECTION: the fixed 16-node cap is REMOVED in the 2025 edition — max nodes are now calculated from Params 34/35/86 via Formulae (3)–(5); the 2016 "up to 16 nodes" statement is corrected in place with the 2016 value recorded as superseded. "10 417 bit/s" corroborated: the 2025 text prints "10,417 kbit/s" (decimal comma) in all three spots = 10 417 bit/s; the 2016 draft HOLD H-01 is closed by the standard itself. Two rows HELD, not filed: Table D.2 Params 105/106 print implausible units ("mΩ" for a timeout, "V" for a time); Table C.1 uses V_S, undefined in the held text. Edition gap: the 2025 text cites ISO 17987-3:2025 and ISO 17987-6:2025; the pack holds 17987-3:2016. All values VERIFIED-against-ISO-17987-4:2025 only. Reviewer verdict PASS WITH FIXES (1 P1, 5 P2, 3 P3 — all fixed before commit except P3-2, recorded with no filing change, open for Marcus's decision). No firmware changed.

**v1.5.65 (2026-12-08)** — ISO 11898-2:2024 Annex A Tables A.7–A.16 (§A.2.5–A.4) extraction filing:

- 7 new API entries in the 'MCP2515 + SWCAN + transceivers' component alongside the filed 2026 delta entry (API 1261 → 1268; RAG 2195 → 2202 chunks; 61 components): OOB comparator (Table A.7: low −8.0 to −0.45 V, high −0.25 to +8.0 V), TXD input (Table A.8: threshold 0.95–1.05 × (VIO/2) V, 20–80 kΩ, matching ±0.05), driver symmetry (Vsym 0.95–1.05) and transmit timeout (tdom 0.80–6.0 ms), SIC-mode timing (tSIC +300/+530 ns, tOOB_LOW(RXD) min +30/+15 ns), FAST-mode timing (tSIC_data max +775 ns, level_1 windows, ADS/DAS symmetry ±30/±20 ns), mode selection (Table A.15: tSymbolNom 45–205 ns, tselect 500–980 ns, tDecode max 5 ns), wake-up (tFilter(long) 0.50–1.45 µs, tFilter(short) 0.15–0.95 µs, tFlag max 250.0 µs). UPDATE notes on the 2026 delta entry, the two set-C entries (3 UNCHANGED rows) and the CAN XL PWM encoding entry.
- H-06 CLOSED with three named exceptions that stay open: B-22 Table A.15 footnote '(8 Mbit/s)' interpretation held; H-01 Table A.16 'see Table A.13' cross-reference slip held as printed; twake value open (Table A.16 points at Clause 5 Table 20, out of scope). R-06 stays held; TJA1051 FD flag untouched. All values VERIFIED-against-ISO-11898-2:2024 only, checked against the filed 2026 delta (no numeric conflict); the 2024 edition is superseded by 2026. Reviewer PASS (0 P1, 0 P2, 5 P3 — all fixed or recorded before commit). No firmware changed.

**v1.5.64 (2026-12-08)** — ISO 11898-2:2024 parameter set C + Annex A (Tables A.1–A.6) extraction filing:

- 6 new API entries in the 'MCP2515 + SWCAN + transceivers' component alongside the filed 2026 delta entry (API 1255 → 1261; RAG 2189 → 2195 chunks; 61 components): set-C loop delay (190 ns, split 80/110 ns) and data-signal timing (Tables 14/17), SIC impedance (75–133 Ω) and timing (Table 18), Annex A SIC/FAST operating principle, modes, SIC recessive/dominant output (Tables A.2/A.3), FAST TX output and driver current (Tables A.4/A.5, 115 mA), FAST receiver input (Table A.6, ±0.1 V dead band) and Figures A.1–A.3. New catalog source S-ISO-11898-2-2024.
- H-06 only PARTLY closed: set C + Annex A.1–A.6 are now filed from the held 2024 full text; Annex A Tables A.7–A.16 were not extracted and still await a follow-up extraction or a fuller 2026 text — SIC coverage must still not be assumed complete. Row R-06 HELD (Table 18 footnote (a) provenance claim is wrong on the 2016 side). All values VERIFIED-against-ISO-11898-2:2024 only, checked against the filed 2026 delta (no numeric conflict); the 2024 edition is superseded by 2026. TJA1051 FD flag untouched. Reviewer PASS WITH FIXES (0 P1, 1 P2, 6 P3 — P2-1 fixed before commit). No firmware changed.

**v1.5.63 (2026-12-08)** — ISO 17987-4:2016 LIN electrical physical layer extraction filing:

- 29 new API entries in the 'LIN protocol research' component (API 1226 → 1255; RAG 2160 → 2189 chunks; 61 components): §5 EPL requirements — bit-rate deviation (12 V, BR_Range_20K ±0.3%/±0.6%, BR_Range_10K ±0.5%/±1.5%/±2.0%), bit timing and sample timing, 12 V and 24 V DC/AC parameters (24 V duty cycles differ: D1 ≥ 0.330, D2 ≤ 0.642, D3 ≥ 0.386, D4 ≤ 0.591), line characteristics, fault modes, ESD/EMI; Annex A peripheral interface design (informative). New catalog source S-ISO17987-4-2016.
- Draft HOLD H-01 closed as corrected per Marcus's explicit 2026-12-08 decision: rows N-59/N-88 filed as "10 417 bit/s" (as printed "10 417 kbit/s"; tBIT 96 µs gives 1/96 µs ≈ 10 417 bit/s, and 10 417 kbit/s would exceed the §1 20 kbit/s ceiling; as-printed wording recorded in both entries). The pack's TJA1027 12 V duty cycles are corroborated by the standard (29 UNCHANGED rows). H-04 stays OPEN (ISO/TR 17987-5 is the API document). Reviewer PASS WITH FIXES (0 P1, 1 P2, 2 P3 — all fixed before commit). No firmware changed.

**v1.5.62 (2026-12-03)** — ISO 11898-4:2004 TTCAN + ISO 11898-3:2006 low-speed fault-tolerant CAN extraction filings:

- 41 new API entries in a new component 'Time-triggered communication —
  TTCAN (ISO 11898-4:2004)' and 32 new API entries in a new component
  'Low-speed fault-tolerant CAN (ISO 11898-3:2006)' (API 1153 → 1226; RAG
  2077 → 2160 chunks; 61 components): FSE model (frame synchronisation
  entity, NOT fault-tolerant), Levels 1/2, system matrix, reference messages,
  NTU/TUR, global time; above 40 up to 125 kbit/s two-wire interface, distributed
  termination, DC parameters, fault classes and failure detection. New catalog
  sources S-ISO-11898-4-2004 and S-ISO-11898-3-2006.
- TTCAN is NOT implemented in M2 firmware; closes no open gap. The 11898-3
  material is BACKGROUND ONLY — it is NOT the M2 SWCAN layer (TH8056 per SAE
  J2411, 33.3 kbit/s, below the 40 kbit/s floor); no row touches the SWCAN
  component. Holds H-01–H-04 open on both (garbled figures / unextracted
  equations) — closable only by the official ISO texts. Reviewer PASS WITH
  FIXES (0 P1, 1 P2 — the '40–125 kbit/s' shorthand corrected to 'above 40 up
  to 125 kbit/s' in the three summary lines). No firmware changed.

**v1.5.61 (2026-11-29)** — ISO 11898-1:2024 CAN XL + CAN FD light extraction filing:

- 53 new API entries in a new component 'CAN XL and CAN FD light /
  ISO 11898-1:2024' (API 1100 → 1153; RAG 2023 → 2077 chunks; 59
  components): XLFF frame layout (arbitration/control/data/CRC/ACK fields,
  ADS/DAS, PCRC/FCRC, CRC-13 39E7 / CRC-32 1F4ACFB13), XL bit stuffing, XL
  error handling, PCS services and bit-time Tables 12/13, TDC/SSP, hard-sync
  cases, PWM encoding/configuration/activation, Annex B/C; FD-light
  responder subset (Annex A). X-22 amends the restricted-operation entry
  (mandatory for XL nodes). New catalog source S-ISO-11898-1-2024 (3rd
  edition 2024-05, 82 pp.; cancels and replaces 11898-1:2015).
- X-40 dropped (duplicate of the filed Bosch note, v1.5.58). Holds H-01–H-04
  open — oscillator-tolerance formulas (3)–(8), FD-light tolerance formulas
  (A.3)–(A.5), PWM depth (Formula (9)), Figure 2 — closable only by the
  official ISO text. Reviewer PASS WITH FIXES. No firmware changed.

**v1.5.60 (2026-11-29)** — ISO 11898-2:2026 HS-PMA delta extraction filing:

- 1 new API entry (API 1099 → 1100; RAG 2022 → 2023 chunks): Clause 5
  restructure, 2026 cancels/replaces 2024, Annex A (SIC + FAST) scope, §3
  terms. 2 amends to the filed 2016 HS-PMA entry: loaded recessive row
  2.137–2.887 V; receiver recessive differential −3.0 → −8.0 V (Tables 7/8).
  New catalog source S-ISO-11898-2-2026 (4th edition 2026-05, 61 pp.).
- The 2024 delta draft is SUPERSEDED and was never filed — no 2024 catalog
  source exists. Both 2026 renders are truncated (iTeh legible only through
  §5.3.8; S3 front matter + Cl. 1–3 only), so set C + Annex A bulk stays
  HOLD (H-06) awaiting a fuller 2026 text. H-03/H-05 resolved; H-07 recorded
  (the 2024 Table 18 footnote (a) provenance claim is wrong vs the held
  2016 PDF). TJA1051 FD flag stays OPEN. Reviewer PASS WITH FIXES. No
  firmware changed.

**v1.5.59 (2026-11-29)** — Chinese J1939 intro extraction filing (SECONDARY):

- 4 new SECONDARY API entries in the J1939 protocol research component
  (API 1095 → 1099; RAG 2017 → 2022 chunks): 8,672 usable PGNs, the 100 ms
  multipacket boundary, the five message types (command defined, other four
  named only), CAN classical frame maxima 127/150 bits. New catalog source
  S-J1939-INTRO-CN-DOC88 (doc88 print, 7 content pages, image-only,
  undated, no edition cited). Primary text SAE J1939-21 NOT held; closes no
  open gap. Reviewer PASS WITH FIXES. No firmware changed.

**v1.5.58 (2026-11-29)** — Bosch CAN FD Specification v1.0 extraction filing:

- Provenance/delta notes only — no new API entries (API unchanged at 1095;
  RAG unchanged): TDC/SSP origin (Ch. 8 §8.1), EDL = FDF / r0 = res mapping,
  fixed-stuff-bit inconsistency (filed FORM-ERROR stands), stuff-count and
  protocol-exception entries are ISO 11898-1:2015 additions with no Bosch
  counterpart, Bosch SJW cap vs filed ISO 1–8 TQ(D), Bosch bus-idle wait vs
  filed ISO protocol-exception + re-integration. Where Bosch and ISO differ,
  the filed ISO value stands. New catalog source S-BOSCH-CANFD-SPEC-2012
  (2012-04-17, 32 pp.). Hold H-01 open (oscillator-tolerance formulas I–V
  fragmented). Reviewer PASS WITH FIXES. No firmware changed.

**v1.5.57 (2026-11-29)** — ISO 14230-2:2016 extraction filing:

- 37 new API entries in a new component 'KWP2000 data link layer
  (ISO 14230-2:2016)' (API 1058 → 1095; RAG 1974 → 2017 chunks; 58
  components): §§7–13 + Annexes A–D filed from the BS ISO 14230-2:2016
  third edition, read in full via the doc88 preview (65/65 pages, no
  login/payment/download). New catalog source S-ISO-14230-2-2016.
- P2 gap CLOSED (no 25–250 ms in the 2016 text; running P2 min 25 ms +
  negotiated Table 19 max; 25–50 ms is the FAST_INIT/W4 init window only),
  0x83 TPI encoding CLOSED, W1–W4 + W5-minimum CLOSED, keyword byte-split
  CLOSED, 255-byte maximum upgraded SECONDARY-TUTORIAL → VERIFIED, P4
  corrected to 5–20 ms. §2 normatively references only ISO 14230-4;
  J1979-DA/J2012-DA are Bibliography only (reviewer catch). Reviewer PASS
  WITH FIXES. No firmware changed.

**v1.5.56 (2026-11-28)** — ISO 14229-2:2021 Annex A + Clause 10 extraction filing:

- 25 new API entries (API 1033 → 1058; RAG 1950 → 1974 chunks): Annex A
  T_PDU interface (3 entries) and Clause 10 timing handling (18 entries —
  tP_Client start/stop, SOM/no-SOM reload split, latency allowance, 0x78
  pending list, tP3_Client_Phys/Func), plus a 4-entry Clause 9 remainder
  (REQ 5.11 tP6_Client, Tables 3/4, REQ 5.21–5.23 + Formulas (1)/(2)).
  tP6_DoIP_Client_Max confirmed to live in ISO 14229-2 (REQ 5.11), no
  numeric value.
- No fixed ms values in Clause 10 (formulas + §10.3 base values only); the
  10 ms server scheduling rate is an example only, never filed as a value.
  Annex A + Clause 10 gap CLOSED; REQ 5.9/5.10/5.12–5.16 and REQ 5.19
  remain as a documented remainder. No firmware changed.

**v1.5.55 (2026-11-27)** — Tier B extraction filing:

- 133 new API entries (API 900 → 1033; RAG 1814 → 1950 chunks):
  ISO 14229-2:2021 Cl. 6–8 session-layer interface (22 entries),
  ISO 17987-3:2016 LIN protocol specification (26 new + 9 corrected entries
  — Tier A HOLD H-03 CLOSED; H-01/H-02 stay OPEN, new H-04 C API needs
  ISO/TR 17987-5), DoIP supporting parts from ISO 13400-1:2011/-3:2016/
  -4:2016 (42 entries in a new component), SAE J1939-22:2021 CAN FD data
  link layer (43 new entries — FD.TP.CM 19712 / FD.TP.DT 19968, 60-byte
  segments, AAh padding, BAM 10 ms, T5 3000 ms).
- No values from unheld texts; -3/-4 are scanned/image-only PDFs filed from
  OCR + visual verification only; ISO 14229-2:2021 Annex A and Clause 10
  remain unextracted. No firmware changed.

**v1.5.54 (2026-11-27)** — Tier A extraction filing:

- 106 new API entries (API 794 → 900; RAG 1698 → 1814 chunks) from five
  held full texts: ISO 13400-2:2019 DoIP transport, ISO 14230-4:2000 KWP2000
  emission systems, ISO 15765-2:2016 ISO-TP remainder, ISO 17987-2:2016 LIN
  remainder, ISO 11898-1:2015 CAN data link. 2 new components (DoIP
  transport, KWP2000 emission systems); 3 new catalog sources.
- No values from unheld texts; no numeric timing value from 14230-4:2000
  (it holds none); no 33 ms claim from 15765-2:2016 (not in the text). No
  firmware changed.

**v1.5.53 (2026-11-27)** — ISO 14229 2022-edition deltas filed from the three
held full texts (ISO 14229-3:2022, 26 pp., 1,332,007 B, md5
`ff84c2729b32830943ef18ac6db01212`; ISO 14229-5:2022, 34 pp., 2,248,416 B,
md5 `5d58c446bfff984bace3b3bc5726c397`; ISO 14229-7:2022, 26 pp., 1,229,542 B,
md5 `0cef8ff6bfad7c9751e4716b0bc88101`):

- UDSonCAN, DoIP and UDSonLIN components re-filed as the 2022 editions (25 new
  API entries, 769 → 794; RAG 1,677 → 1,698 chunks, net −4 gap chunks; 54
  components). 0x86 concurrent-request rules annotated 2012-only (the 2022
  edition states none); §11 "shall" corrected to "may"; router-ECU sentence,
  time-stamp note and single-data-format rules removed as 2013-only; per-class
  LIN matrix gap closed by absence (one LIN-wide Table 2); catalogue entry's
  DRAFT-INFERRED readings confirmed to VERIFIED-against-ISO-14229-7:2022.
- No values from unheld texts; no ISO 13400-2 content; no numeric timing
  values filed (all three texts defer to ISO 14229-2). No firmware changed.

**v1.5.52 (2026-11-27)** — Audit patch (ChatGPT standards audit, adjudicated 2026-11-27):

- Doc-drift corrected: README "What's new" extended v1.5.24–v1.5.51; Workflow
  "12-question" → 24; Layout `gaps.yaml` description corrected; SCHEMA.md
  step 7 "5-question" → 24; Evidence-labels section extended to the suffixed
  grades in use.
- RAG now indexes the 172 open component gap strings (1,505 → 1,677 chunks;
  new `gap-<component-slug>-<nn>` chunks, `status: UNVERIFIED`; 15
  closed/historical strings are not chunked).
- New structured `grade` field on all 54 software components (overview grade
  verbatim where stated, otherwise first-grade-token majority (SCHEMA.md)),
  carried on RAG chunks alongside the unchanged `status` field; NRC 0x78
  wording corrected to its v1.5.48 VERIFIED-against-ISO-14229-2:2021 grade.
- Limits kept: no values from unheld texts filed; no new VERIFIED entries
  added; two grades corrected and one removed per review (see SCHEMA.md
  `grade`); no other grade re-graded; no existing chunk ID changed; no
  firmware changed.

**v1.5.51 (2026-11-26)** — ISO 14229 series filings (VERIFIED against held full texts):

- ISO 14229-1:2020 deltas: 0x29 Authentication added (9 sub-functions, RSID
  0x69, clause 16 security sub-layer), 0x83 removed, 19 new NRCs (usable
  total 59), 0x19 report types 0x0F–0x13 deleted / 0x1A + 0x56 added.
  14229-1:2026 is now current, so the 2020 filing is one edition behind.
- New components: UDSonCAN (14229-3:2012), UDSonIP/DoIP (14229-5:2013,
  reference-only), UDSonK-Line (14229-6:2013), UDSonLIN (14229-7:2015,
  research-only). API 753 → 769; chunks 1,485 → 1,505.
- 0x29 is NOT a firmware service. The K-Line filing does NOT resolve the open
  P2 discrepancy. No firmware changed.

**v1.5.50 (2026-11-26)** — ISO 15031-5:2006 first-edition text consulted:

- Service 05 TIDs $03–$0A + manufacturer scaling groups and Service 08
  (TID $01 only) filed VERIFIED-against-ISO-15031-5:2006.
- Service 05 $01/$02 byte count corrected 2 → 1; Modes 02/03/04/07 formats
  and Mode 09 infotypes $00–$0A upgraded SECONDARY → VERIFIED; $08 mnemonic
  corrected IGNCNTR → IGNCYCCNTR.
- Mode $0A and Mode 09 infotype $0B are NOT in the 2006 edition and stay
  SECONDARY. API 743 → 753. No firmware changed.

**v1.5.49 (2026-11-26)** — ISO-TP addressing schemes (VERIFIED-against-ISO-15765-2:2016):

- Normal / normal fixed / extended / mixed (§10.3, Tables 24–33): normal
  fixed 0x18DAttss / 0x18DBttss, mixed 0x18CEttss / 0x18CDttss + N_AE in data
  byte 1, N_TAtype #1–#8, functional-SF-only rule.
- DIFFERENCE recorded (not a fix proposal): firmware MIXED_29 puts AE in the
  CAN ID; the standard puts N_AE in data byte 1. API 742 → 743. No firmware
  changed.

**v1.5.48 (2026-11-26)** — §9.5 CLOSED (VERIFIED-against-ISO-14229-2:2021 full text):

- S3_Client reload 2,000 ms and S3_Server timeout 5,000 ms (0/+200 ms)
  directly verified; Table 6 start/stop rules, §9.6 timer resources, §9.7
  error handling (max two client retries) filed.
- P2 25–50 vs 25–250 ms discrepancy NOT resolved — ISO 14230-2:2016 final
  text still the arbiter. No firmware changed.

**v1.5.47 (2026-11-26)** — Six-PDF ISO gap analysis filed in full:

- New components: KWP2000 physical layer (ISO/WD 14230-1, May 1994; WD-1994
  grade), DoIP D-PDU API ComParams (Softing, SECONDARY-VENDOR,
  reference-only), Modes 02 and 05 (SECONDARY).
- Mode 09 closed with the five never-held infotypes ($00/$02/$04/$06/$0A);
  ISO/SAE catalog crumbs from the teaching decks.
- Follow-up (same version): build.py now emits one RAG chunk per API entry
  pack-wide (732 → 1,474 chunks). No firmware changed.

**v1.5.46 (2026-11-25)** — UDS SID/NRC extraction from held ISO 14229-1:2013:

- SID table upgraded DRAFT-INFERRED → VERIFIED-against-ISO-14229-1:2013
  (26/26 agree, no content change); full Annex A NRC table added (40 usable
  codes + 0x00 + reserved ranges); 0x19 report types extended (0x10–0x19,
  0x42, 0x55); decoder counts updated (M2 22 / SuperB 21).
- Correction: no 0x2A / 0x63 / 0x68 / 0xC5 / 0xC7 gap ever existed in the pack
  SID table. No firmware changed.

**v1.5.45 (2026-11-24)** — SAE J1939-03 MAY2021 supplementary filing:

- Second held copy of the same 51-page document verified content-identical to
  the Nov 15 copy; 8 entries filed for the -03 material the 2026-10-23
  research component did not cover (diagnostic-methods map, OSI layer map,
  physical-layer specifics incl. CARB 500k rule, OBD address-claim rules,
  DA-vs--73 split, service-tool auto-detection, MIL aggregation, VOBD).
- Correction: tonight's file is a second copy, not a first holding — the pack
  has held J1939-03 since 2026-10-23. J1939 firmware remains unauthorized.

**v1.5.44 (2026-11-24)** — Claude audit corrections:

- N_Br/N_Cs performance formulas corrected to the additive form (ISO
  15765-2:2016 Table 21); ISO 9141-2 message maximum corrected 260 B → 11 B
  against the held IBR PDF; tachograph attribution for Regulation (EU)
  2016/799; STmin reserved-value divergence closed by Tier A N22; holdings
  size/MD5 data added. No firmware changed.

**v1.5.43 (2026-11-24)** — Modes 03/07/0A DTC reporting filed:

- New component (SECONDARY): stored/pending/permanent DTC response formats
  with the transport-dependent count byte — no count byte on non-CAN, count
  byte second on CAN.
- OPEN: firmware dtcScan() parses CAN DTC responses with no count-byte skip —
  no code change on theory alone; a clean-Bolt dtc run cannot settle it.

**v1.5.42 (2026-11-24)** — Mode 01 PIDs $A1–$DC filed:

- The 55 PIDs the OBDb JSON defines in $A1–$DC — the last open Mode 01
  range — filed as a new component, VERIFIED-via-OBDb; closes the hold
  carried since v1.5.40. All 205 Mode 01 PIDs the JSON defines are now filed.
  No firmware changed.

**v1.5.41 (2026-11-24)** — Mode 09 vehicle information filed:

- The 7 rows held since the 2026-11-15 OBDLink audit — message-count
  infotypes 01/03/05/07/09 and IUMPR 08/0B — filed as a new component,
  SECONDARY (Wikipedia), not the standard text. J1979 / ISO 15031-5 text
  still unconsulted. No firmware changed.

**v1.5.40 (2026-11-24)** — DashLogic OBD-II pages checked and filed:

- Mode 01 PID table completed to $9F (+13 entries; $61–$9F as a new 63-entry
  component) and J1962 manufacturer pinout variants filed (6 entries); both
  reproductions were incomplete and DashLogic itself carries copy errors, all
  adjudicated against the OBDb JSON before filing. No firmware changed.

**v1.5.39 (2026-11-16)** — GM Mode 06 full table filed as a JSON companion:

- 761-row 2018–19 v2.0 table at `data/gm-mode06-2018-19-v2.0.json` with a
  pointer entry in the GM component (UASID-24 count corrected 222 → 225 on
  re-parse). No YAML entries beyond the pointer; no firmware changed.

**v1.5.38 (2026-11-15)** — GM Mode $06 definitions + ISO 15031-6 DTC definitions filed:

- ISO 15031-6 entries (6) in the ELM327 + STN component (DTC 2nd-digit
  per-system matrix, N22 closed); new GM Mode 06 component (9 entries,
  VERIFIED-via-GM-DOC); Mode 06 firmware status mapped. Mode 09 still held.
  No firmware changed.

**v1.5.37 (2026-11-15)** — Mode 01 PID table completed:

- The 37 remaining audit-table rows filed — 34 VERIFIED-via-OBDb, PIDs 05/0C
  also datasheet-verified; support-bitmap PIDs 00/20/40 absent from the JSON
  and stay INFERRED. All 78 Mode 01 table PIDs now filed. Mode 09 still held.

**v1.5.36 (2026-11-15)** — Marcus's old-hard-drive files mined:

- Mode 01 PID table verified via the OBDb J1979 JSON (new 47-entry
  component, VERIFIED-via-OBDb); J1939-03 gap closures; Chinese GB/T 14229
  draft UDS tables (SID table, 0x19 report types 0x01–0x0F, NRC 0x78 /
  P4Server rules). Mode 09 still held. No firmware changed.

**v1.5.35 (2026-11-15)** — OBDLink RE findings — ISO standards catalog only:

- ISO 15031-1 to -7, 14229-1 to -8, 15765-1/-2/-4, 14230-1/-2/-4, 27145-1 to
  -6, 11898-1 to -3 part titles filed as INFERRED catalog entries
  (S-OBDLINK-RE). PID tables (N11/N14) NOT filed — the ELM327 datasheet
  carries no PID tables; 42 Mode 01 + 7 Mode 09 rows need J1979/15031-5 text.
  No firmware changed.

**v1.5.34 (2026-11-15)** — SparkFun OBD-II guide filing + ISO 11898-2 duplicate registration:

- Consolidated DLC 16-pin pinout table, K-line 260/255-byte maxima, DTC
  structure, OBD-II mandate context (SECONDARY-TUTORIAL). The uploaded ISO
  11898-2:2016 PDF is a byte-identical duplicate of the v1.5.29 copy —
  registered only, no value changed. No firmware changed.

**v1.5.33 (2026-11-11)** — DeepSeek 0x83 / W5 corrections + P2_Client / S3_Client check:

- 0x83 TPI values corrected to 0x00/0x01/0x02/0x03 against DIS 1996 §5.3.2;
  W5 corrected to tester-side minimum 300 ms, no maximum; P2_Client /
  P2*_Client filed as formulas from the ISO 14229-2:2021 Clause 9 Tables 3/4
  seller preview; S3_Client 2000 ms filed as implementation-corroborated;
  0x78 spacing 0.3 × tP2*_Server_Max added. No firmware changed.

**v1.5.32 (2026-11-11)** — Tier 1 lawful-source paraphrase filing + Perplexity M2 Protocol Reference corrections:

- P2/P2*/S3 as implementation-corroborated; KWP P1–P4 corroborated from EU
  law with the P2 normal-max discrepancy recorded unresolved (DIS 1996
  25–50 ms vs EU Appendix 8 25–250 ms); ISO-TP N_* / FC numbers confirmed as
  agreeing with 2024-citing implementations; TJA1027 Rslave corrected to
  30 kOhm typ; W0 2 ms min added; hand-rolled CAN_BR 12-TQ table added as
  DERIVED; due_can 1 Mbit/s CAN_BR 0x00062233 recorded. No firmware changed.

**v1.5.31 (2026-10-29)** — ISO 15765-2:2016 full-text filing + ISO 14230-2 DIS 1996 draft filing:

- N_* timeouts and N_Result names upgraded to direct text; WFTmax error
  corrected; STmin-reserved divergence recorded; KWP2000 normal/extended P
  sets split; P2max encoding + 0x78 rule + W1–W4 draft values + 0x83
  documentation added. No firmware changed.

**v1.5.30 (2026-10-29)** — Bosch bit-timing completion filing:

- Oscillator-tolerance formulas and 1.58% maximum, node-delay measurement
  method, generic register encoding and configuration procedure,
  synchronisation diagnostic quirk (SAM3X CAN controller component). No
  firmware changed.

**v1.5.29 (2026-10-29)** — ISO 11898-2:2016 HS-PMA cross-check against the TJA1051:

- ISO high-speed transceiver requirements filed (Tables
  2/3/5/6/8/9/10/11/13/14/15/16/20); TJA1051 loop-delay and timeout
  cross-checked; FD transceiver flag narrowed (not resolved); CAN0/CAN1
  wake-up recorded as not implemented. No firmware changed.

**v1.5.28 (2026-10-27)** — Other-projects ISO consensus filing (cite-only):

- Hobby K-line timeout tables, compiled K-line reference ranges, iwanders
  OBD9141 timing model, ecu-tool 0x83, ELM emulator stored-only pattern +
  genuine ATSW/ATKW semantics, ELM ATPP scope, ISO-TP default divergence —
  6 new quirks, cite-only, no code copied. W-timing conflict NOT closed. No
  firmware changed.

**v1.5.27 (2026-10-26)** — Sim-accuracy correction:

- Stale Step-2/B1 sim entries corrected against the vA20 tree; new dedicated
  landed-sim component; gaps.yaml header corrected (7 open → 1 open, G-SB-06
  only); G-SB-08 demoted (16 MB SuperB was a designer's future intent, not a
  shipped variant). No firmware changed.

**v1.5.26 (2026-10-23)** — Research unparked:

- LIN component deepened (node configuration services, LDF structure, ISO
  17987-3:2025 changes, 14229-7:2022 responder classes, SAE J2602-1:2021
  deltas); new J1939 protocol research component (17 entries). Research only;
  firmware for both protocols remains unauthorized.

**v1.5.25 (2026-10-22)** — OBD drop (Car Scanner profiles + OBDb):

- Car Scanner connection-failure gap narrowed — its own Bolt profile uses a
  plain-vanilla ELM sequence, so the failure sits in our response behavior,
  not exotic app demands; in-car debug-on log still the decider. Cross-filed
  in OEM DB v1.5.3.

**v1.5.24 (2026-10-21)** — ISO-standards research drop mined and verified:

- Preview-grade gap fillers filed: iTeh previews of ISO 15765-2:2024, ISO
  14229-1:2026, ISO 14229-2:2021, ISO 14230-2 (each labeled PREVIEW ONLY) +
  OBD Clearinghouse K-line white paper. The drop's own master index and
  extraction status were rejected as fabricated and NOT filed.

**v1.5.23 (2026-10-19)** — Gemini notebook analysis:

- `software.yaml`: NRC 0x78 failure mode corroborated a THIRD time — the
  notebook supplies the precise terminology: P2_CAN (the timer reset on 0x78)
  vs P2*_CAN (the extended wait), the CAN-transport timers distinct from the
  UDS application P2/P2*.
- `software.yaml`: MITM interlock design note — entering a programming session
  (0x10 0x02) must clear/suspend MITM rules and gateway mappings, never
  silently re-enable them; covered by the mode-quiesce safety invariant.
- Rejected, not filed: the notebook's N_As<25/N_Bs<75/N_Cr<150 ms timing table
  is mislabeled [VERIFIED] — those are the legislated-OBD (ISO 15765-4)
  values, not general ISO 15765-2 (1000 ms, triple-sourced); its
  PDC/DMA-for-CAN recommendation conflicts with the SAM3X mailbox
  architecture.

**v1.5.22 (2026-10-19)** — ChatGPT protocol reference gap-fillers:

- `software.yaml`: ISO 14229-1:2026 published (June 2026) — UDS verification
  is against the 2013 edition; 2026 service-catalogue deltas unreviewed;
  ISO 14229-2:2021 (session-layer timing) identified — consulting it closes
  the last unverified UDS foundation item.
- `bee-link.yaml`: M2<->SuperB UART bottleneck note — 115200 baud with
  no hardware flow control gates app-facing throughput.
- `software.yaml`: CAN_SR clear-on-read (mailbox read clears status),
  EMAC/DoIP future note; NRC 0x78 failure mode corroborated (2nd source).

**v1.5.21 (2026-10-19)** — Research gaps complete:

- `software.yaml`: CAN FD + LIN component entries; ISO-TP cross-check
  (N_Bs/N_Cr 1000 ms triple-sourced VERIFIED — the v1.5.21 distinction our
  timing work relies on); bus-off correction; Claude gap-fillers folded in.

**v1.5.20 (2026-10-18)** — Job G SD entries refreshed; SD Phase 3 marked finished:

- `software.yaml`: "SD card slot" entry rewritten — was "zero firmware use";
  now documents the shipped HSMCI+FatFs SD logging (vA5.0 Phase 1+2,
  vA6.0 ignore-CD, vA8.0 Phase 3 CAN-frames-to-CRTD, vA9.0 mount retry;
  all field-verified).
- `software.yaml`: Job G gap "SD logging / FAT stack — future feature"
  marked SHIPPED.
- Status correction: SD Phase 3 is FINISHED (shipped vA8.0, field-verified
  with a 211,350-line CAN tap) — it had been stale-labeled PARKED.

**v1.5.19 (2026-10-18)** — Protocol blind-spot audit:

- `software.yaml`: five new gaps — NRC 0x78 wait-behavior unverified and
  29-bit ISO-TP path untested (Job C); STN-mode fidelity never tested,
  ATAT adaptive timing a no-op with unknown app impact, OBD mode matrix
  never enumerated (Job B).
- `software.yaml`: Job A bus-off gap strengthened with code verification
  (`noteBusOff()` is counter-only; SAM3X has no recovery path).

**v1.5.18 (2026-10-18)** — B2 differential re-run vs Ircama upstream 4.0.0:

- `software.yaml`: the ATMR monitor-poisoning finding is NOT a fork artifact —
  upstream also answers `?` to ATMR and our side's sequencing corruption
  reproduces on vA9.0. Upstream 37 SAME / 31 DIFF vs fork-run 39/29; upstream
  newly implements `0900`. Findings 2 and 3 stand.
- Firmware repo: `sim/oracle/elm_diff_20261018_upstream.txt` + crosscheck
  addendum (commit `cbdfa64`, docs-only).

**v1.5.17 (2026-10-18)** — Parked items: V33RU section read, license checks,
macchina/LIN cross-check:

- `software.yaml`: V33RU Automotive Security section read — filed as a
  threat-landscape pointer, defensive scope only, no techniques mined.
- `_meta.yaml`: Ircama license VERIFIED CC BY-NC-SA 4.0 (was AMBIGUOUS);
  isotp-cpp MIT still UNVERIFIED (no LICENSE file).
- `software.yaml`: macchina/LIN cross-check DONE — pack S-SW-LIN entry
  matches the repo (lin_stack v2.0, PIO bit-banging, still maintained).

**v1.5.16 (2026-10-18)** — Job C gaps: STmin pacing revisit trigger + B1-stale corrections:

- `software.yaml`: new Job C gap — STmin pacing revisit trigger. Keep B1's
  wall-clock pacing while the sim suite is small; convert to the virtual
  clock when the suite gets slow/flaky or the virtual-time bench lands; do
  not churn before.
- `software.yaml`: two B1-stale Job C gap entries corrected — "Sim ECU
  BS/STmin fix still owed" → BS remainder only (STmin done); "Sim ECU: no
  accepted 0x27 key" → sim accepts a key post-B1 via the test-only flow.

**v1.5.15 (2026-10-18)** — Job C update for B1/B2:

- `software.yaml`: "Sim ECU ignores BS/STmin" quirk rewritten — STmin now
  wall-clock-paced (B1, superseding the logical-STmin agreement), BS still
  ignored; severity hazard→gotcha.
- `software.yaml`: "Sim ECU 0x27" quirk rewritten — sim now runs a test-only
  unlock flow (B1; not any OEM algorithm); 0x10-rejects-0x04 stands.
- `software.yaml`: 2 new API entries (sim request-side MF reassembly; sim
  0x10 P2/P2* fixtures — 50 ms / 5000 ms); 32-bit-escape entries qualified
  as firmware-only; new B2 quirk — OBD modes 03/04/07/09 surface UDS NRCs
  instead of NO DATA (report-only).

**v1.5.14 (2026-10-18)** — ISO-TP N_Result code set filed:

- `software.yaml`: new API entry "ISO-TP N_Result codes" — 10 network-layer
  result codes (N_OK, N_TIMEOUT_A/Bs/Cr, N_WRONG_SN, N_INVALID_FS,
  N_UNEXP_PDU, N_WFT_OVRN, N_BUFFER_OVFLW, N_ERROR), paraphrased; our
  firmware's FC_TIMEOUT / stream-drop behaviors mapped to the matching
  codes. Closes the ISO-TP error-info gap.
- `source/_meta.yaml`: 2 new catalog sources (S-LISHEN2-ISOTP-C,
  S-DRIFTREGION-ISO14229) — both implementations' 10-code sets agreed
  identically; ISO 15765-2 text not directly consulted (evidence grade
  recorded).

**v1.5.13 (2026-10-17)** — Nuggets link-list survey + ELM327-emulator fork
correction:

- `software.yaml`: new component "Nuggets link-list survey" — 22 entries
  (Ircama/ELM327-emulator, canforge, py-uds, EcuBus-Pro, uds_standard, ECUS
  stack, isotpp, muki01 CAN/K-line, can_uds, ATEMall, uds-address,
  libautomotive, ecu-simulator, uds-simulator, OBDIICodes, Baud_Rate_Finder,
  automotive-can-test-platform, isotp-cpp, awesome-connected-things-sec);
  license flags recorded exactly as surveyed.
- `software.yaml`: ELM327-emulator entry re-pointed at Ircama upstream;
  serignemor noted as a 2026 fork carrying an older snapshot (B2's
  differential used the fork).
- `source/_meta.yaml`: 23 new catalog sources.

**v1.5.12 (2026-10-16)** — K-line library cite-only filing:

- `software.yaml` (J1850 + K-line component): 2 new API entries (5-baud
  KW1/KW2 handshake; KW1281/DS2/KW82 framing shapes) + 7 quirks (timing
  cross-check, 5.5 s wake-up delay, W-timing table + W2 UNVERIFIED flag,
  fast-init comparison, auto-detect order, license/boundary note).
- `source/_meta.yaml`: new catalog source S-OBD2-KLINE-LIB (GPL-3.0 +
  commercial dual license; ECU files not public; header wording not
  independently verified).

**v1.5.11 (2026-10-16)** — Job C UDS claims verified against ISO 14229-1:2013:

- `software.yaml`: verification-pass quirk — all UDS-side claims checked
  against the standard (paraphrased, no standard text reproduced); 4
  corrections filed; gaps corrected (0x29 is a 2020-edition service; 8
  undocumented 2013 services listed; nrcText 0x14/0x81 decoder gap).
- `source/_meta.yaml`: S-ISO-14229-1 upgraded from public-summaries basis
  to direct standard verification.

**v1.5.10 (2026-10-16)** — ISO-TP gap-fills from the UDS book ch. 3.2:

- `software.yaml`: 2 new API entries — ISO-TP N_* timing set completed
  (N_As/N_Ar/N_Br/N_Cs) + functional addressing is single-frame only
  (request side); 1 new quirk — no per-frame retransmit (SN loss aborts,
  whole-message retry).
- `source/_meta.yaml`: new catalog source S-UDS-BOOK; gaps note records
  ISO 15765-2 itself remains unconsulted.

**v1.5.9 (2026-10-15)** — openxc/uds-c filed + iso14229 entry refreshed:

- `software.yaml` (awesome-list survey component): new openxc/uds-c
  entry — Ford OpenXC UDS + OBD-II C library, BSD-3-Clause, client-only,
  dormant since Aug 2021; secondary client-side cross-check reference.
- `software.yaml`: iso14229 entry refreshed — actively maintained,
  cited by Mercedes-Benz ARDEP + B&R Automation Runtime, compared in an
  SAE fuzz-testing paper; remains the primary UDS cross-check target.

**v1.5.1–v1.5.8 (2026-10-14–2026-10-15)** — hardware+protocol expansion
(Jobs A–G) + awesome-list survey filing:

- `software.yaml`: 7 new protocol/hardware reference components — SAM3X
  CAN controller semantics (v1.5.1, incl. the 4504922 post-mortem
  correction), ELM327 + STN protocol behavior (v1.5.2), ISO-TP + UDS
  essentials (v1.5.3), MCP2515 + SWCAN + transceivers (v1.5.4, incl.
  three vendored-lib TX-path defects), Flash/EFC + boot + power (v1.5.6),
  J1850 + K-line protocol (v1.5.7), unused hardware inventory (v1.5.8).
- `software.yaml`: awesome-list survey (v1.5.5) — ranked inventory from
  the four iDoka lists (python-udsoncan, ELM327-emulator, GM LAN bible,
  UDSim, iso14229 + isotp-c, opendbc, macchina/LIN, ldfparser, ICSim,
  panda, ...).
- New evidence sources: S-SAE-J1850, S-ISO-9141-2, S-ISO-14230-2,
  S-ISO-15765-2, S-ISO-14229-1 (paywalled standards, facts paraphrased
  from public summaries), S-ELM327-DS, S-STN-FRPM, S-STN1170-DS,
  S-AWESOME-* (4 lists).

**v1.5.0 (2026-10-14)** — software-layer expansion (approved scope brief):
verified init recipes and hardware quirks for due_can, SWCAN,
ArduinoCore-sam, and ESP32 Arduino core.

- `software.yaml`: 3 new due_can quirks (8-TQ SJW constraint violation in
  2.1.6, set_baudrate TQ selection with 500k@84MHz worked example,
  begin()/init() return semantics + ownership-flag pattern).
- `software.yaml`: 3 new Single-Wire-CAN-mcp2515 quirks (safe recover
  sequence, bus-off flag-clear + TX-abort ordering, quiesce-before-switch
  invariant).
- `software.yaml`: 4 new components — M2 boot recipe, ArduinoCore-sam
  peripheral notes (EFC 256-byte pages, analogReadResolution, PIO
  interrupts), SuperB boot recipe, ESP32 Arduino core notes (UART0 Bee
  link, 4MB OTA layout, NVS/WiFi/BT).
- New evidence sources S-SW-DUECAN216, S-SW-SWCANV, S-SW-MARCUSM2,
  S-SW-ARDCORE in the catalog; `docs/eval-software-layer.md` adds the
  fixed code-generation eval prompt set (validation gate #3).

**v1.4.0 (2026-10-06)** — new software section: 22 audited components from
Marcus's `Software_And_libraries` collection (five-agent source audit, every
claim VERIFIED with file:line evidence):

- `software.yaml`: API surfaces, init sequences, hardware usage, and quirk
  notes for due_can, mcp2515, SWCAN, can_common, LIN, J1850, M2_12VIO,
  due_wire, JC_EEPROM, M2_SD_HSMCI, M2RET, ELM327_Emulator, OBD2Scan, Onyx M2
  + SuperB firmware, dbc.h, and ESP32 support libs (215 API entries, 105
  quirks).
- Verified software hazards now in the pack: due_can `begin()` drives enable
  pins 50/48 HIGH (safe form `begin(baud, 255)`); mcp2515's five return-value
  bugs; LIN checksum/parity/read bugs (lin_stack cannot talk to itself);
  J1850 `easy_send` heap overflow; due_wire `endTransmission()` returns byte
  count, not status; JC_EEPROM calls `Wire.setClock()`, which due_wire lacks;
  onyx-superb BLE config characteristics with no pairing.
- RAG chunks 381 → 530; validation test extended 18 → 24 questions (Q19–Q24
  cover the software hazards).

**v1.3.2 (2026-10-05)** — 3.3V LDO part identity confirmed via the PCB-01015
BOM:

- `constraints` → `m2-power-rail-architecture`: U3 = STMicroelectronics
  LD39200PU33R (3.3V, 2A, VDFN-6-EP 3x3mm) per S-BOM-01015 row 29 — resolves
  the v1.3.1 web-research "marking not legible" open item.
- Physical-chip visual confirmation still pending (Marcus volunteered to
  inspect the chip).

**v1.3.1 (2026-10-05)** — resolved the last two field-research gaps (web scour
+ local primary-source verification):

- Pin-48 buck resolved (G-C-09): the v1.2.0 premise was wrong — Arduino
  init()'s "drive every pin LOW" loop calls digitalWrite(), which on a
  never-pinMode'd pin only disables the pull-up; PC10 stays high-Z, the
  R6/R8 divider holds TPS54328 EN at ~2.97 V, and the +5V buck runs with no
  firmware involvement. PS_BUCK is a vestigial hook: it takes effect ONLY on
  an explicit pinMode(48, OUTPUT), and driving it LOW then shuts the buck
  off. No Macchina doc, forum thread, or firmware drives pin 48.
- New constraints: `init-gpio-pullup-semantics` (the most misunderstood init()
  behavior on the M2), `power-architecture` (12V→TPS54328→+5V→3.3V LDO→SAM3X;
  USB 5V reaches the rail via Schottky D1, bypassing the buck), and
  `j1850-no-transceiver` (discrete LM317L/LM393 circuit, no transceiver IC,
  settles in microseconds — no firmware delay needed after enabling pin 49).
- 2 gaps remain, both out of scope: SuperBx schematic (G-SB-06) and the
  hypothetical 16MB variant.
- Validation test extended 16 → 18 questions (pin-48 + J1850 settling).

**v1.3.0 (2026-10-05)** — final thoroughness pass (5 tracks):

- NEW `source/bom.yaml`: full BOM component inventory — PCB-01015 R1 (M2
  Processor board, 36 items / 124 placements) + PCB-01016 R1 (M2 Interface
  board, 64 items / 222 placements), mechanically transcribed from the Macchina
  BOM CSVs (part numbers character-exact).
- Current-sense math closed (G-C-06): ZXCT1109 G_T = 4 mA/V → 0.884 V/A chain
  gain, 0.911 mA per ADC LSB, full-scale 3.73 A (coincides with D4 clamp),
  comparator trip I = 1.131 × V_DAC1 (0.62–3.11 A window).
- AT firmware UART resolved (G-SB-02): factory image is stock esp-at
  v1.0.0.0-205-g7de2bd8, factory_param erased → AT port is UART1 (TX=GPIO17 /
  RX=GPIO16 @ 115200); NOT reachable via the Bee socket (UART0 only).
- Sleep current qualified (G-SB-05): 5 µA is chip-level *hibernation*, deep
  sleep is 10 µA; no Espressif module-level number exists.
- Rendered-schematic audit corrected 2 pack errors: U7/U8 are **TJA1027** (not
  TJA1021); EEPROM WP resistor is **R27** and decoupling cap **C22** (not R37/C52).
  BOM independently confirms U7=TJA1027, U9=TJA1051.
- 3 more gaps closed; 4 remain open (see `gaps.yaml`).
- Validation test extended 12 → 16 questions.

**v1.2.0 (2026-10-05)** — local deep-dive (14 new primary-source citations)
+ online research pass:

- NEW `source/superb-conflicts.yaml`: SuperB-side resource/peripheral map —
  8 conflicts (SC1–SC8: strapping pins, ADC2 vs WiFi, UART defaults vs Bee
  socket, SPI-flash pins, JTAG overlap, GPIO26 LED/DAC, GPIO25 DAC, GPIO34–39
  input-only) + 4 ownership invariants — closes G-C-11.
- M2 circuit facts: pin 48 BUCK_nDIS polarity (LOW = disable; +5V buck runs
  by default from the R6/R8 divider, no firmware needed); pin 75 I_SENSE_EN
  active-HIGH; SWC_M0/SWC_M1 → TH8056 MODE0/MODE1 full table + transition
  timings; 12VIO driver polarities — ch1–3 source active-HIGH, **ch4–6 sink
  active-LOW (GPIO LOW = sinking ON)**; 0.75 A as-built fuses (docs say ~1A);
  no flyback diodes; V_SENSE divider R34/R48 ratio 0.18033; I_SENSE topology
  (OVER_CURRENT has no hardware pullup — firmware must enable PD1's internal
  pullup); J5 pins 15–26 full table; TP1–4 = JTAG, ERASE_S → PC0 active-high.
- 21 gaps resolved/closed; 7 remain open (see `gaps.yaml`).
- Validation test extended 8 → 12 questions.

## Layout

```
~/workspace/m2-superb-knowledge/
  README.md        # this file
  SCHEMA.md        # documents the canonical YAML format (the contract)
  source/          # CANONICAL single source of truth — hand-editable YAML
    _meta.yaml     # pack version, method, evidence labels, primary-source catalog
    m2-pins.yaml   # 96 M2 pins + 12 pseudo-pins + serial ports
    superb-pins.yaml
    bee-link.yaml  # M2<->SuperB socket mapping, UART, flashing
    conflicts.yaml # M2 conflicts + ownership invariants (+ dropped claims)
    superb-conflicts.yaml  # SuperB-side resource/peripheral map (v1.2.0)
    constraints.yaml
    gaps.yaml      # open gaps: 1 open (G-SB-06); the 213 gap notes on individual components live in software.yaml gaps arrays (v1.5.27, v1.5.52, v1.5.53, v1.5.54, v1.5.55, v1.5.57, v1.5.59, v1.5.62, v1.5.63)
    bom.yaml       # full BOM component inventory, both boards (v1.3.0)
  schemas/         # JSON Schema validating each source/*.yaml
  scripts/
    build.py       # ONE command rebuild: source/*.yaml -> generated/
  generated/       # NEVER hand-edited; rebuilt by scripts/build.py
    json/          # one JSON per source + index.json + pin-lookup.json
    wiki/          # human-readable Markdown with evidence citations
    rag-chunks.jsonl
```

## Workflow

Edit `source/*.yaml`, then rebuild:

```bash
python3 scripts/build.py
```

The build parses the YAML, validates against `schemas/`, runs cross-reference
checks (pin references, evidence source IDs), regenerates `generated/`, and
runs the 24-question validation test. It fails loudly on any check — fix the
source, never the generated files.

## Evidence labels

Every fact carries evidence (`source` + `ref` location + label):

- **VERIFIED** — confirmed in a primary source, cited.
- **UNVERIFIED** — could not be confirmed; never guessed.
- **INFERRED** — reasoned from verified nets/names; not probed on hardware.

Most facts carry a finer suffixed grade stating *how* they were verified (see
SCHEMA.md `grade`): `VERIFIED-against-ISO-14229-1:2013`,
`VERIFIED-against-ISO-14229-1:2020`, `VERIFIED-against-ISO-14229-2:2021`,
`VERIFIED-against-ISO-14229-3:2012`,
`VERIFIED-against-ISO-14229-6:2013`,
`VERIFIED-against-ISO-14229-3:2022`, `VERIFIED-against-ISO-14229-5:2022`,
`VERIFIED-against-ISO-14229-7:2022`,
`VERIFIED-against-ISO-15031-5:2006`, `VERIFIED-against-ISO-15031-6`,
`VERIFIED-against-J1979`, `VERIFIED-against-SAE-J1939-03-2021`,
`VERIFIED-via-OBDb`, `VERIFIED-via-GM-DOC`, `VERIFIED-via-S-ELM327-DS`,
`DIRECT-2016`, `SECONDARY`, `SECONDARY-TUTORIAL`, `SECONDARY-VENDOR`,
`DRAFT-INFERRED`, `WD-1994`, `PREVIEW-2021`, `PREVIEW-1999`,
`IMPL-CORROBORATED`, `DIRECT-DIS1996`, `VERIFIED-in-datasheet`,
`VERIFIED-in-source`. Software components carry their grade in a structured
`grade` field; RAG chunks generated from a software component carry it too.

Open gaps: 1 in `gaps.yaml` (G-SB-06) plus 213 gap notes in `software.yaml`
component `gaps` arrays, of which 191 open strings are indexed as RAG
`gap-` chunks, each with what would verify it; the 22 closed/historical
strings are not chunked. Gaps are never dropped or silently resolved.

## Corrections this pack preserves

- M2 pins 71/74 (`CAN0_CS`/`CAN1_CS`) are TJA1051 **silent-mode** controls,
  NOT SPI chip selects.
- The PIOC16 "single callback slot" claim is **CONTRADICTED** by
  ArduinoCore-sam `WInterrupts.c` (`callbacksPioC[32]`).
- due_can defaults `CAN0_EN=50`/`CAN1_EN=48` stomp J1850_PWM_VPW (pin 50) and
  the +5V buck enable (pin 48) — invariant INV-DUECAN-EN: always pass 255.
- 12VIO sink channels 4–6 are **active-LOW** (GPIO LOW = sinking ON); ch1–3
  source active-HIGH. Driving a sink channel HIGH turns it OFF.
- The v1.0.0-flagged "M2-passthrough flashing cannot work" discrepancy was a
  pin-misread: v1.1.0 verified XB_MULT4 = Bee pin 7 = SuperB IO0, so the
  Button2 sequence (IO0 low at reset → download boot) IS schematic-consistent.
- Arduino pins 96–107 are **pseudo-pins** (peripheral masks), NOT physical —
  code generators must never emit them as pin numbers.

## Using with a local LLM

**Option 1 — RAG / embeddings.** Drop `generated/rag-chunks.jsonl` into your
embeddings pipeline. Each line is a self-contained chunk:

```json
{"id":"m2-pin-49","title":"M2 Arduino pin 49 (PB5, PS_J1850_9141)",
 "text":"M2 Arduino pin 49 = SAM3X PB5 = PS_J1850_9141. ...",
 "evidence":["S-VARCPP:variant.cpp:232 [VERIFIED]"],"status":"VERIFIED",
 "source_file":"m2-pins.yaml"}
```

Chunk `text` always stands alone — it repeats the full pin identity
(Arduino pin + SAM3X port pin + signal name), so retrieved chunks are
interpretable without surrounding context. Software chunks additionally carry
a `grade` field — the component's structured evidence grade (e.g. `WD-1994`,
`SECONDARY-VENDOR`) — alongside the unchanged `status` field; see Evidence
labels above.

**Option 2 — direct JSON lookup.** For deterministic pin questions, query
`generated/json/pin-lookup.json` directly instead of relying on retrieval:

- `pin-lookup.json → m2 → "49"` — full record for M2 Arduino pin 49
- `pin-lookup.json → m2_pseudo → "103"` — pseudo-pin records (with warnings)
- `pin-lookup.json → superb_gpio → "26"` — SuperB record by ESP32 GPIO
- `pin-lookup.json → superb_module_pin → "11"` — by WROOM-32D module pin

**Option 3 — example prompts.** The kind of pin-level questions this pack
answers (all validated in `generated/wiki/validation.md`):

1. *"Which M2 Arduino pin powers the J1850/ISO9141 transceiver rails, and
   what polarity? Show the init code."*
   → Pin 49 (PB5, PS_J1850_9141); HIGH = rails powered — but only after pin
   50's mode select is settled (INV-PWR49).

2. *"Can I use TC2 channel 7 for J1850 PWM RX while SWCAN SOF capture is
   running? What's the conflict?"*
   → No — conflict C2 (HIGH): both are TC2_CH7's TIOA/TIOB lines; one channel
   mode register, mutually exclusive (INV-TC7).

3. *"I'm using due_can on the M2. What enable pin do I pass to Can0.begin()
   and Can1.begin(), and why?"*
   → Always 255. The library defaults (50/48) drive J1850_PWM_VPW and the
   +5V buck enable — `Can1.disable()` with defaults would collapse the +5V
   rail (C4, INV-DUECAN-EN).
