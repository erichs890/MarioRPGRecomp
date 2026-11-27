# CLAUDE.md — stella-recomp

Recompilação estática de Super Mario RPG (Switch, 2023, "Stella") para PC
(Windows/Linux x86-64), no modelo do Witch-Time. Objetivo técnico e didático
com o mesmo peso. **Leia `docs/STATUS.md` primeiro** — ele diz onde parou.

## Layout local (difere do prompt original)

- O dump fica em `0100BC0018138000/exefs` e `0100BC0018138000/romfs` (não em
  `dump/`). O caminho está em `config/target.toml` → `target.dump_dir`.
- Build travada: 1.0.1, `main` build ID `97f9664cfb2721546954cdeb3b303a4c`.
  `python tools/stella.py verify` precisa passar antes de qualquer etapa.

## Regras inegociáveis

- Nunca versionar nada do dump ou derivado dele (código, assets, chaves, SDK,
  strings copiadas do binário). Gerados vão em `targets/ build/ cache/
  runtime/gen/ analysis/` (ignorados). Conferir `git status` antes de commitar.
- Não descriptografar nada. Se algo vier criptografado, parar e avisar.
- Código vindo de Witch-Time / B2recomp / ssbu-recomp é GPL-3.0: manter
  cabeçalhos, `NOTICE.md` e créditos (Zexyen, K0NL, Denkishi).
- Pedir confirmação antes de operações destrutivas (apagar, mover o dump,
  sobrescrever trabalho).
- Não copiar código descompilado do jogo para o repositório.

## Como trabalhar

- Fases 0–8 (inventário → referência → análise REA → IL2CPP → lifter → runtime
  HLE → NVN→Vulkan → CRI/áudio → recursos de PC). Em cada fase: fazer, testar,
  escrever capítulo em `docs/aprendizado/` (com Mermaid quando ajudar),
  atualizar `docs/STATUS.md`.
- Incrementos pequenos e testáveis. Preso muito tempo? Parar, descrever o que
  tentou, propor alternativas.
- REA: registrar evidência (endereço, disassembly), não só conclusões. Quando
  REA e Ghidra discordarem ou faltar evidência, marcar como **hipótese**.
- Comentar o código pensando num estudante. Clareza > esperteza.
- Fim de sessão: atualizar STATUS.md, listar próximos 3 passos, commit só de
  código e docs próprios.
- Escrever em português.
