# UPSTREAM — código importado do Witch-Time

Origem: https://github.com/Zexyen/Witch-Time, commit
`e82d8b147e974b4f9676e3b3246f72e69d55ad40` (2026-11-27). Licença: GPL-3.0
(`LICENSE`; cópias em `runtime/LICENSE` e `lifter/LICENSE`).
O aviso original deles está, sem alterações, em `docs/NOTICE-witch-time.md`;
o histórico de mudanças do runtime em relação ao ssbu-recomp está em
`runtime/UPSTREAM.md`, e o do lifter em `lifter/README.md`.

Linhagem: ssbu-recomp (Denkishi) → B2recomp (K0NL) → Witch-Time (Zexyen) → aqui.

## O que foi copiado (commit "Importa ... (cópia fiel)")

| Caminho | Conteúdo |
|---|---|
| `tools/wtbuild/` | pipeline de build em Rust (lifter em `src/lifter/`) |
| `tools/lifter-check/` | verificação do lifter contra o Unicorn |
| `lifter/` | entradas do lift do SDK e licença |
| `runtime/` | runtime completo (C), incluindo `third_party/` |
| `LICENSE` | texto da GPL-3.0 |

## O que NÃO foi copiado

| Caminho | Motivo |
|---|---|
| `tools/wtbuild/src/switch/` | extrai NSP/XCI **descriptografando** NCAs com as chaves do console. Regra deste projeto: só trabalhamos com `exefs/` e `romfs/` já extraídos. |
| `launcher/`, `android/`, `scripts/`, `tests/`, `config/`, `docs/` | fora do escopo por enquanto |

## Alterações nossas

Toda alteração em arquivo copiado é marcada com `[stella]` no código e listada
aqui, com data.

(nenhuma neste commit — cópia fiel, exceto a ausência de `src/switch/`, sem a
qual o `wtbuild` ainda não compila; o commit seguinte corrige isso.)
