# Power Bomberman para Android

[Read in English](README.md)

[Power Bomberman](https://www.bombermanboard.com/viewtopic.php?t=1925) é um jogo de fãs, não oficial, de Bomberman para computador.
Este app roda a **versão Linux, 0.7.8c**, em celulares Android, com botões de toque que você organiza do seu jeito e suporte a controles.

**O jogo não vem junto.** Ele é gratuito, mas pertence aos seus autores: você baixa na página deles. Este projeto não é feito nem apoiado por eles.

<p align="center">
  <img src="docs/images/launcher-pt.png" height="290" alt="O app: Jogar, Controles, Opções, Arquivos do jogo, Atualizar, Ajuda">
  <img src="docs/images/battle.png" height="290" alt="Uma batalha com os botões de toque">
</p>

## O que você precisa

- Um celular ou tablet com **Android 10 ou mais novo** e processador ARM de 64 bits.
- Cerca de **1,3 GB** livres durante a instalação e 700 MB depois.

## Instalação

1. Baixe o arquivo `.apk` nas [versões publicadas](https://github.com/laurorual/Power-Bomberman-Android/releases) e abra. O Android pede permissão para instalar apps de fora da loja.
2. Abra o app e toque em **Abrir a página oficial**. Baixe a versão **Linux**, `powerbomberman078c_linux.tar.gz` (551 MB). Não descompacte.
3. De volta ao app, toque em **Escolher o arquivo** e selecione o download. Depois de instalar, o app oferece apagar esse arquivo.
4. Toque em **Jogar**. A primeira abertura prepara as fases do jogo e leva alguns minutos, só dessa vez.

## Controles

| Botão | No jogo |
|--|--|
| Direcional | Andar |
| A | Bomba, confirmar |
| B, C, D, L, R | Os botões de mesmo nome do jogo |
| START | Pausa |
| CHAT | Conversa, em uma sala online |
| ☰ ou o gesto Voltar | Menu do app: continuar, controles, salvar e sair |

- **Toque:** em *Controles, Botões de toque*, você move, muda o tamanho, a transparência ou esconde cada botão, ou parte dos modelos *Simples*, *Completo* e *Canhoto*.
- **Controles externos:** conecte por Bluetooth nas configurações do celular ou pelo cabo. Os botões de toque somem sozinhos. Até quatro pessoas jogam no mesmo celular, e os botões podem ser trocados.
- Quando o jogo pede um texto, como o seu apelido, o teclado do celular abre.

## Atualizações

Ao abrir, o app procura uma versão nova, no máximo uma vez por dia. *Atualizar* mostra o que mudou e instala; o jogo e o seu progresso continuam como estão.

## Seu progresso

Ele continua lá quando você atualiza o app ou instala o jogo de novo. **Desinstalar o app apaga o progresso:** antes, guarde uma cópia em *Arquivos do jogo, Guardar uma cópia*.

## Algo deu errado?

Envie o registro (log): *Ajuda, Enviar o registro* (ou *Salvar o registro*), e abra uma [issue](https://github.com/laurorual/Power-Bomberman-Android/issues) contando o que você estava fazendo. Ele tem o modelo do celular, as opções do app e o que o jogo escreveu nas últimas três aberturas. Nada é enviado sozinho.

## Para desenvolvedores

A documentação técnica está em inglês: veja o [README em inglês](README.md#for-developers).

## Créditos e licenças

- À equipe do Power Bomberman, pelo jogo. O ícone dele, que este app também usa, pertence a ela.
- [box64](https://github.com/ptitSeb/box64), de ptitSeb e colaboradores (MIT).
- [Jersey 10](https://github.com/scfried/soft-type-jersey), a letra dos títulos, dos autores do Soft Type Project (OFL).
- [OpenAL Soft](https://github.com/kcat/openal-soft), de Chris Robinson e colaboradores (LGPL).

O código deste projeto usa a [licença MIT](LICENSE). As licenças de tudo o que vai no app estão em [`licences`](app/src/main/assets/licences/README.txt) e no app, em *Ajuda*.
