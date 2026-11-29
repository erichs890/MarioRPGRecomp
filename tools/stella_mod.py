#!/usr/bin/env python3
"""stella_mod.py — ferramenta para CRIAR mods do Forest Maze (stella-recomp). Guia completo: docs/MODS.md.

Um mod é uma pasta dentro de mods/ :

    mods/<nome>/romfs/...        arquivos que substituem (ou somam) os do jogo, no mesmo caminho do romfs
    mods/<nome>/textures/*.png   texturas trocadas por hash (ver WT_TEXDUMP em docs/MODS.md)

Instalar um mod é copiar a pasta para mods/ ; desinstalar é apagar a pasta. Nada no dump é alterado.

Comandos:
    novo <nome>                              cria o esqueleto de um mod
    listar                                   mostra os mods instalados e o que cada um traz
    textos-exportar <idioma> <saida.json>    extrai os textos do jogo para um JSON editável
    textos-importar <entrada.json> <nome>    grava os textos traduzidos no mod <nome>
    idiomas                                  lista os idiomas que o jogo tem

Tradução, em resumo:
    python tools/stella_mod.py textos-exportar eng_us traducao.json
    (edite o campo "texto" de cada entrada; não mexa em "id", "arquivo" nem "original")
    python tools/stella_mod.py textos-importar traducao.json minha-traducao

Como os textos ficam guardados. Os arquivos data_tbl/lang/menu_text_<idioma>.tbl (menus, nomes) e
message_<idioma>.tbl (falas) são objetos .NET gravados pelo BinaryFormatter. Cada texto é um registro
"BinaryObjectString":  06 | id do objeto (4 bytes) | tamanho (inteiro de 7 bits por byte) | texto em UTF-8.
Como cada registro leva o próprio tamanho e o formato não guarda deslocamentos, dá para trocar um texto por outro de
tamanho diferente só reescrevendo o registro. Nas falas aparecem códigos de controle (ESC, \\u001b no JSON, seguido de
uma letra): são cores, pausas e ícones de botão — mantenha-os na tradução.

Este script NÃO vai junto com nenhum dado do jogo: o JSON exportado contém texto do jogo e é só seu (não o publique;
publique o mod, que quem tem o jogo instala). A pasta mods/ é ignorada pelo git.
"""
import json
import os
import sys

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANG_REL = "Data/StreamingAssets/data_tbl/lang"
LANG_DIR = os.path.join(RAIZ, "targets", "romfs", *LANG_REL.split("/"))
MODS = os.path.join(RAIZ, "mods")
TIPOS = ("menu_text", "message")


def ler_tamanho(d, j):
    """Inteiro de tamanho variável do .NET: 7 bits por byte, o bit alto diz 'continua'. Devolve (valor, próxima posição)."""
    n = sh = 0
    while True:
        b = d[j]
        j += 1
        n |= (b & 0x7F) << sh
        sh += 7
        if not b & 0x80:
            return n, j
        if sh > 28:
            return -1, j


def escrever_tamanho(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def registros(d):
    """Acha os registros BinaryObjectString de um .tbl. Devolve [(posição, fim, id, texto)].

    É uma varredura: procura o byte 06 seguido de um id plausível e de um texto UTF-8 válido. Textos vazios são
    ignorados (não dá para distingui-los de outros dados com segurança, e não há o que traduzir neles)."""
    out = []
    i = 0
    while i < len(d) - 6:
        if d[i] == 6:
            oid = int.from_bytes(d[i + 1:i + 5], "little")
            n, j = ler_tamanho(d, i + 5)
            if 0 < n < 20000 and 0 < oid < 4_000_000 and j + n <= len(d):
                try:
                    s = d[j:j + n].decode("utf-8")
                except UnicodeDecodeError:
                    s = None
                # um texto de verdade não tem bytes de controle além de quebra de linha, tab e ESC
                if s is not None and all(c >= " " or c in "\n\r\t\x1b" for c in s):
                    out.append((i, j + n, oid, s))
                    i = j + n
                    continue
        i += 1
    return out


def caminho_tbl(tipo, idioma):
    return os.path.join(LANG_DIR, f"{tipo}_{idioma}.tbl")


def cmd_idiomas():
    if not os.path.isdir(LANG_DIR):
        sys.exit(f"Não achei {LANG_DIR}. Rode antes o pipeline (o passo 'convert' extrai o romfs).")
    langs = sorted(f[len("menu_text_"):-4] for f in os.listdir(LANG_DIR) if f.startswith("menu_text_") and f.endswith(".tbl"))
    print("Idiomas do jogo:", " ".join(langs))
    print("O jogo escolhe pelo idioma do Windows; para forçar, use 'language = ...' em config/graphics.ini.")
    print("Uma tradução nova (por exemplo pt-BR) entra NO LUGAR de um desses: em geral eng_us.")


def cmd_exportar(idioma, saida):
    entradas = []
    for tipo in TIPOS:
        p = caminho_tbl(tipo, idioma)
        if not os.path.isfile(p):
            sys.exit(f"Não achei {p}. Veja os idiomas com: python tools/stella_mod.py idiomas")
        d = open(p, "rb").read()
        regs = registros(d)
        for _pos, _fim, oid, s in regs:
            entradas.append({"arquivo": tipo, "id": oid, "original": s, "texto": s})
        print(f"{tipo}_{idioma}.tbl: {len(regs)} textos")
    with open(saida, "w", encoding="utf-8") as f:
        json.dump({"idioma": idioma, "entradas": entradas}, f, ensure_ascii=False, indent=1)
    print(f"Gravado {saida} ({len(entradas)} entradas). Edite o campo \"texto\".")
    print("Atenção: esse arquivo contém texto do jogo. Não o publique nem o coloque no repositório.")


def cmd_importar(entrada, nome):
    doc = json.load(open(entrada, encoding="utf-8"))
    idioma = doc["idioma"]
    destino = os.path.join(MODS, nome, "romfs", *LANG_REL.split("/"))
    os.makedirs(destino, exist_ok=True)
    total = 0
    for tipo in TIPOS:
        d = open(caminho_tbl(tipo, idioma), "rb").read()
        novos = {e["id"]: e for e in doc["entradas"] if e["arquivo"] == tipo and e["texto"] != e["original"]}
        out = bytearray()
        pos = trocados = 0
        avisos = []
        for ini, fim, oid, s in registros(d):
            e = novos.get(oid)
            if e is None:
                continue
            if e["original"] != s:  # o JSON veio de outra versão/idioma: não arriscar
                avisos.append(oid)
                continue
            t = e["texto"].encode("utf-8")
            out += d[pos:ini] + b"\x06" + oid.to_bytes(4, "little") + escrever_tamanho(len(t)) + t
            pos = fim
            trocados += 1
        out += d[pos:]
        if avisos:
            print(f"  aviso: {len(avisos)} entradas de {tipo} não batem com o jogo (ids {avisos[:5]}...): ignoradas")
        if trocados:
            alvo = os.path.join(destino, f"{tipo}_{idioma}.tbl")
            open(alvo, "wb").write(out)
            print(f"{tipo}: {trocados} textos trocados -> {os.path.relpath(alvo, RAIZ)}")
        total += trocados
    if not total:
        print("Nenhum texto foi alterado no JSON (o campo \"texto\" está igual ao \"original\").")
    else:
        print(f"Pronto. O mod '{nome}' vale na próxima vez que o jogo abrir (não precisa reconstruir).")


def cmd_novo(nome):
    base = os.path.join(MODS, nome)
    if os.path.exists(base):
        sys.exit(f"Já existe mods/{nome}.")
    os.makedirs(os.path.join(base, "romfs"))
    os.makedirs(os.path.join(base, "textures"))
    with open(os.path.join(base, "LEIA-ME.txt"), "w", encoding="utf-8") as f:
        f.write(f"Mod: {nome}\nAutor: \nO que faz: \n\n"
                "romfs/     arquivos que substituem os do jogo (mesmo caminho do romfs, ex.: romfs/Data/StreamingAssets/...)\n"
                "textures/  texturas trocadas por hash: <hash de 16 dígitos>_qualquer_nome.png\n"
                "Guia: docs/MODS.md\n")
    print(f"Criado mods/{nome}/ (romfs/, textures/, LEIA-ME.txt).")


def cmd_listar():
    if not os.path.isdir(MODS):
        print("Não há pasta mods/ ainda. Crie um mod com: python tools/stella_mod.py novo <nome>")
        return
    nomes = sorted(n for n in os.listdir(MODS) if os.path.isdir(os.path.join(MODS, n)) and not n.startswith("."))
    if not nomes:
        print("mods/ está vazia.")
    for n in nomes:
        base = os.path.join(MODS, n)
        arqs = sum(len(fs) for _r, _d, fs in os.walk(os.path.join(base, "romfs")))
        tex_dir = os.path.join(base, "textures")
        tex = len([f for f in os.listdir(tex_dir) if f.lower().endswith(".png")]) if os.path.isdir(tex_dir) else 0
        print(f"{n}: {arqs} arquivos de romfs, {tex} texturas")
    print("Ordem: entre dois mods que trocam a mesma coisa, vence o de nome que vem depois em ordem alfabética.")
    print("Desligar um mod sem apagar (só a parte de romfs): em config/mods.ini, seção [mods], linha  <nome> = off")


def main(a):
    if len(a) == 2 and a[0] == "novo":
        cmd_novo(a[1])
    elif a == ["listar"]:
        cmd_listar()
    elif a == ["idiomas"]:
        cmd_idiomas()
    elif len(a) == 3 and a[0] == "textos-exportar":
        cmd_exportar(a[1], a[2])
    elif len(a) == 3 and a[0] == "textos-importar":
        cmd_importar(a[1], a[2])
    else:
        print(__doc__)
        sys.exit(1)


if __name__ == "__main__":
    main(sys.argv[1:])
