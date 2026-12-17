# stella-recomp

Projeto acadêmico e didático de **recompilação estática** de *Super Mario RPG*
(Nintendo Switch, 2023, codinome interno "Stella") para PC x86-64, no modelo do
[Witch-Time](https://github.com/Zexyen/Witch-Time).

> Este repositório **não contém** código, assets, chaves ou SDK da Nintendo, nem
> nada derivado do jogo. Você precisa do seu próprio dump (`exefs/` + `romfs/`
> já extraídos). Tudo que é gerado a partir dele fica em pastas ignoradas pelo git.

## Uso (até agora)

```powershell
python tools/stella.py verify
```

`verify` confere se o seu dump é exatamente a build travada em
[`config/target.toml`](config/target.toml) (versão 1.0.1, `main` build ID
`97f9664cfb2721546954cdeb3b303a4c`). Qualquer outra build é recusada.

Pipeline (importado do Witch-Time; precisa de Rust e clang — ver `docs/STATUS.md`):

```powershell
cargo build --release --manifest-path tools/wtbuild/Cargo.toml
```

```powershell
tools/wtbuild/target/release/wtbuild.exe setup --dump 0100BC0018138000 --only lift
elease\wtbuild.exe setup --dump 0100BC0018138000 --only lift
```

## Documentação

- [`docs/STATUS.md`](docs/STATUS.md): onde o projeto está e próximos passos.
- [`docs/aprendizado/`](docs/aprendizado/): capítulos didáticos, um por fase.

## Licença

GPL-3.0 (o projeto vai reaproveitar lifter e runtime do Witch-Time, que é GPL-3.0).
Veja [`NOTICE.md`](NOTICE.md).
"# MarioRPGRecomp" 
