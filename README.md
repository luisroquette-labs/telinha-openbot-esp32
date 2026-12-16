# Telinha do OpenBot para ESP32

Uma tela de mesa que mostra os seus agentes do OpenBot. Quando um deles para e espera por você, a telinha avisa, e você responde com um toque.

Projeto independente, sem vínculo oficial com o OpenBot nem com a Waveshare.

## Antes de comprar a placa, leia

- **Placa certa:** Waveshare **ESP32-S3-Touch-LCD-7B** (tela de 7", 1024 x 600, 16 MB de flash e 8 MB de PSRAM). Outra ESP32, mesmo com tela de 7", não funciona sem mudar o código.
- **Computador:** este passo a passo é para **Mac**, com o OpenBot instalado nele. Não há versão para Windows.
- **O Mac precisa ficar ligado**, acordado e com a ponte aberta. Se ele dormir, a telinha fica sem conexão.
- **Mesma rede:** a placa e o Mac precisam estar no mesmo Wi-Fi. A placa só enxerga redes de **2,4 GHz**.
- **Precisa usar o Terminal.** Separe uma tarde se for a sua primeira vez com ESP32.
- **Pode parar de funcionar:** a ponte lê arquivos internos do OpenBot. Uma atualização do app pode mudar esses arquivos. Nesse caso a tela mostra "Bridge precisa de atualização" e o código precisa de ajuste.

## Como funciona

```
OpenBot no Mac  ->  ponte (programa no Mac)  ->  Wi-Fi de casa  ->  telinha
```

São duas pastas: `ponte` (o programa do Mac) e `firmware` (o programa gravado na placa).

## 1. Instale o que falta no Mac

1. [Google Chrome](https://www.google.com/chrome/), usado para desenhar os mascotes.
2. [Homebrew](https://brew.sh/), um instalador de programas.
3. No Terminal:

   ```sh
   brew install uv node git
   ```

4. [ESP-IDF 6.0](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/get-started/index.html), a ferramenta oficial que grava a placa. Siga o guia da Espressif até o comando `idf.py --version` responder.

## 2. Baixe e prepare a ponte

```sh
git clone https://github.com/luisroquette-labs/telinha-openbot-esp32.git
cd telinha-openbot-esp32/ponte
uv sync
cd mascot && npm ci --ignore-scripts && npm run build && cd ..
uv run python -m bridge_openbot certs
```

O último comando cria um certificado e uma senha só seus, guardados no Mac em `~/Library/Application Support/bridge-openbot`. **Nunca publique essa pasta.**

Se aparecer erro com `ipconfig`, o seu Wi-Fi não é a interface `en0`. Descubra o IP em Ajustes > Wi-Fi > Detalhes e use `certs --ip SEU_IP`. Nos passos 4 e 5, acrescente `--host SEU_IP`.

## 3. Grave a placa

Ligue a placa ao Mac pela porta USB-C marcada como **UART**. No mesmo Terminal em que o `idf.py` funciona, dentro da pasta `ponte`:

```sh
cd ../firmware
mkdir -p main/certs
cp "$HOME/Library/Application Support/bridge-openbot/ca.pem" main/certs/ca.pem
idf.py set-target esp32s3
idf.py build
ls /dev/cu.*
```

O último comando lista as portas. A da placa costuma ter `usbserial`, `usbmodem` ou `wchusbserial` no nome. Use a sua no lugar de `PORTA`:

```sh
idf.py -p PORTA flash
```

## 4. Conte à placa qual é o seu Wi-Fi

```sh
cd ../ponte
uv run python -m bridge_openbot provision PORTA
```

O programa pede o nome e a senha da rede, envia para a placa pelo cabo e não guarda a senha no Mac. Ela fica gravada na placa.

## 5. Ligue

Primeiro, um teste com agentes inventados:

```sh
uv run python -m bridge_openbot serve --fake
```

Se o Mac perguntar sobre conexões de entrada, permita. A telinha deve mostrar três agentes de exemplo. Pare com `Ctrl+C` e ligue com os seus agentes:

```sh
uv run python -m bridge_openbot serve
```

Deixe essa janela aberta. Para aprovar pedidos e responder pela tela, ative **Scripts locais** no OpenBot, nos agentes que você quer controlar. Sem isso, a telinha só mostra.

## Se algo der errado

| O que acontece | O que fazer |
|---|---|
| Tela sem conexão | Confira se a janela da ponte está aberta, se o Mac está acordado e se os dois estão na mesma rede de 2,4 GHz. |
| `cert SAN lacks ...` | O IP do Mac mudou. Rode `certs` e depois `provision PORTA` de novo. Para evitar, reserve um IP fixo para o Mac no roteador. |
| `main/certs/ca.pem missing` | Faltou copiar o certificado do passo 3. |
| `board did not confirm ...` | Feche outros programas que usam a porta, confira se o cabo está na entrada UART e tente de novo. |
| "Ative Scripts locais no OpenBot" | Ative a opção nos agentes, dentro do OpenBot. |
| Mascote diferente do app | É normal. Aqui o desenho é sorteado por este projeto. |

## Cuidados

- A telinha mostra trechos das conversas e aprova pedidos de verdade. Deixe-a onde só você alcance.
- Não abra as portas 8765 e 8767 do Mac para a internet.
- Vendeu ou perdeu a placa? Apague `config.json` da pasta do passo 2, rode `certs` para criar outra senha e troque a senha do Wi-Fi.

## O que foi testado

A cada mudança, o GitHub roda os testes e compila o firmware. A versão original roda numa placa de verdade. **Esta cópia pública ainda não foi gravada numa placa**, e os mascotes e alguns textos mudaram nela.

A pasta `ponte/deploy` instala a ponte num servidor Ubuntu que já roda o OpenBot. É um caminho avançado, sem passo a passo aqui.

## Licença

Apache 2.0. Veja `LICENSE` e `NOTICE`. O código vem como está, sem garantia nem suporte.
