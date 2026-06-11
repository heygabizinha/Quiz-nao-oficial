#include <stdio.h>  // funções padrão (printf, snprintf)
#include <string.h>  // manipulação de memória e strings (memset)
#include <stdbool.h>   // tipo bool (true/false)

#include "freertos/FreeRTOS.h" // sistema de tarefas do ESP32
#include "freertos/task.h" // delays e tarefas
#include "driver/gpio.h" // controle dos pinos GPIO
#include "esp_log.h" // logs no monitor serial
#include "esp_random.h" // números aleatórios do ESP32
#include "esp_rom_sys.h" // delay em microsegundos

// ================= LCD =================
#define LCD_RS 14   // seleciona se é comando ou dado no LCD
#define LCD_EN 27   // habilita leitura do LCD
#define LCD_D4 26   // linha de dados D4
#define LCD_D5 25   // linha de dados D5
#define LCD_D6 33   // linha de dados D6
#define LCD_D7 32   // linha de dados D7

// ================= LED =================
#define LED_VERDE 2     // LED de acerto
#define LED_VERMELHO 5  // LED de erro

// ================= BOTÕES =================
#define BOTAO_SIM 18    // botão SIM (resposta verdadeira)
#define BOTAO_NAO 19    // botão NÃO (resposta falsa)

static const char *TAG = "QUIZ";

// ================= CGRAM (CARACTERES CUSTOM) =================
uint8_t char_star[8] = {
    0b00100,
    0b10101,
    0b01110,
    0b11111,
    0b01110,
    0b10101,
    0b00100,
    0b00000
};

uint8_t char_heart[8] = {
    0b00000,
    0b01010,
    0b11111,
    0b11111,
    0b01110,
    0b00100,
    0b00000,
    0b00000
};

uint8_t char_check[8] = {
    0b00000,
    0b00001,
    0b00011,
    0b10110,
    0b11100,
    0b01000,
    0b00000,
    0b00000
};

uint8_t char_x[8] = {
    0b00000,
    0b10001,
    0b01010,
    0b00100,
    0b01010,
    0b10001,
    0b00000,
    0b00000
};

// ================= STATE =================
typedef enum {
    STATE_MENU,
    STATE_SELECT,
    STATE_QUESTION,
    STATE_WAIT,
    STATE_FINAL
} state_t;

state_t state;
state_t last_state = -1;

// ================= LCD LOW LEVEL =================
void lcd_enable()
{
    gpio_set_level(LCD_EN, 1);
    esp_rom_delay_us(5);
    gpio_set_level(LCD_EN, 0);
    esp_rom_delay_us(100);
}

void lcd_nibble(uint8_t nibble)
{
    gpio_set_level(LCD_D4, (nibble >> 0) & 1);
    gpio_set_level(LCD_D5, (nibble >> 1) & 1);
    gpio_set_level(LCD_D6, (nibble >> 2) & 1);
    gpio_set_level(LCD_D7, (nibble >> 3) & 1);
}

void lcd_send(uint8_t val, uint8_t mode)
{
    gpio_set_level(LCD_RS, mode);

    lcd_nibble(val >> 4);
    lcd_enable();

    lcd_nibble(val & 0x0F);
    lcd_enable();
}

void lcd_cmd(uint8_t cmd)
{
    lcd_send(cmd, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
}

void lcd_clear()
{
    lcd_cmd(0x01);
    vTaskDelay(pdMS_TO_TICKS(2));
}

void lcd_set_cursor(int row, int col)
{
    uint8_t addr;

    switch(row)
    {
        case 0: addr = 0x80 + col; break;
        case 1: addr = 0xC0 + col; break;
        case 2: addr = 0x94 + col; break;
        case 3: addr = 0xD4 + col; break;
        default: addr = 0x80 + col;
    }

    lcd_cmd(addr);
}

void lcd_print(const char *txt)
{
    while(*txt)
        lcd_send(*txt++, 1);
}

// ================= CGRAM =================
void lcd_create_char(uint8_t location, uint8_t charmap[])
{
    location &= 0x7;

    lcd_cmd(0x40 | (location << 3));

    for(int i = 0; i < 8; i++)
        lcd_send(charmap[i], 1);
}

// ================= INIT =================
void lcd_init()
{
    vTaskDelay(pdMS_TO_TICKS(50));

    gpio_set_direction(LCD_RS, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_EN, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D4, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D5, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D6, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D7, GPIO_MODE_OUTPUT);

    lcd_nibble(0x03); lcd_enable();
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_nibble(0x03); lcd_enable();
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_nibble(0x03); lcd_enable();
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_nibble(0x02); lcd_enable();

    lcd_cmd(0x28);
    lcd_cmd(0x0C);
    lcd_cmd(0x06);
    lcd_clear();

    // Caracteres
    lcd_create_char(0, char_star);//estrela
    lcd_create_char(1, char_heart);//coração
    lcd_create_char(2, char_check);//certo
    lcd_create_char(3, char_x);//errado


}

// ================= GPIO =================
void gpio_init()
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL<<BOTAO_SIM) | (1ULL<<BOTAO_NAO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);

    gpio_set_direction(LED_VERDE, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_VERMELHO, GPIO_MODE_OUTPUT);
}

// ================= BOTÃO =================
bool botao(int pin)
{
    if(gpio_get_level(pin) == 0)
    {
        vTaskDelay(pdMS_TO_TICKS(40));

        if(gpio_get_level(pin) == 0)
        {
            while(gpio_get_level(pin) == 0)
                vTaskDelay(pdMS_TO_TICKS(10));

            return true;
        }
    }
    return false;
}

// ================= PERGUNTAS =================
typedef struct {
    const char *l1;
    const char *l2;
    bool resposta;
} Pergunta;

Pergunta eletro[10] = {
    {"      LED e um", "       diodo?", true},
    {"   Curto circuito", "   queima placa?", true},
    {"    Corrente DC", "      varia?", false},
    {"   Volt e unidade", "     de tensao?", true},
    {"    Fio eletrico", "     e isolante?", false},
    {"  LED funciona sem", "     resistor?", false},
    {"  Capacitor guarda", "      energia?", true},
    {"      Ohm mede", "    resistencia?", true},
    {"  Terra e fase sao", "      iguais?", false},
    {"   Fonte AC gera", " corrente alternada?", true}
};

Pergunta geografia[10] = {
    {"   Brasil fica na", "      America?", true},
    {"   Japao fica na", "      Europa?", false},
    {"Saara e", "deserto?", true},
    {"Groenlandia e", "um pais?", false},
    {"    Africa e", "     continente?", true},
    {"  Russia fica em ", " dois continentes?", true},
    {"    Russia e uma", "       ilha?", false},
    {"     Amazonia fica", "   so no Brasil?", false},
    {"Oceano Pacifico ", "e o maior?", true},
    {"   Egito fica na", "       Asia?", false}
};

Pergunta aleatorio[10] = {
    {"864*639 e igual a", "550.096?", false},
    {"Agua ferve a", "100C?", true},
    {"Sol e planeta", "do sistema?", false},
    {"Lua e estrela", "verdade?", false},
    {"Dia tem 24", "horas?", true},
    {"Computador pensa", "sozinho?", false},
    {"   C e linguagem", "    programacao?", true},
    {"Terra e redonda", "esfera?", true},
    {"Fogo e frio", "ao mesmo tempo?", false},
    {"   Brasil fica na", "   Europa?", false}
};

Pergunta culinaria[10] = {
    {"Arroz e feito", "com agua?", true},
    {"Pizza e uma", "bebida?", false},
    {"Sal deixa", "doce?", false},
    {"Ovo vem da", "galinha?", true},
    {"Macarrao e", "massa?", true},
    {"Acucar e", "salgado?", false},
    {"Leite vem da", "vaca?", true},
    {"Bolo vai ao", "forno?", true},
    {"Cafe e uma", "fruta?", false},
    {"Feijao e", "leguminosa?", true}
};

Pergunta games[10] = {
    {"Mario e da", "Nintendo?", true},
    {"Minecraft e", "jogo?", true},
    {"PS5 e da", "Microsoft?", false},
    {"Pac-Man e", "personagem?", true},
    {"Xbox e da", "Sony?", false},
    {"Tetris usa", "blocos?", true},
    {"Zelda e jogo", "de corrida?", false},
    {"Fortnite e", "online?", true},
    {"Pokemon tem", "criaturas?", true},
    {"GTA e sobre", "fazenda?", false}
};

Pergunta esportes[10] = {
    {"Futebol usa", "bola?", true},
    {"Basquete usa", "cesta?", true},
    {"Volei usa", "raquete?", false},
    {"Brasil ganhou", "Copas?", true},
    {"Natacao e na", "agua?", true},
    {"Tenis usa", "raquete?", true},
    {"Gol e do", "basquete?", false},
    {"Maratona e", "corrida?", true},
    {"Futebol tem", "11 jogadores?", true},
    {"Xadrez e", "esporte?", true}
};

// ================= GAME =================
int categoria = 0;
int pontos = 0;
int totalPerguntas = 10;
int perguntasRespondidas = 0;
int indicePergunta = -1;

bool usadaE[10];
bool usadaG[10];
bool usadaA[10];
bool usadaC[10];
bool usadaGM[10];
bool usadaES[10];

// ================= BANCO =================
Pergunta* get_banco()
{
    switch(categoria)
    {
        case 0: return eletro;
        case 1: return geografia;
        case 2: return aleatorio;
        case 3: return culinaria;
        case 4: return games;
        case 5: return esportes;
    }
    return eletro;
}

bool* get_usada()
{
    switch(categoria)
    {
        case 0: return usadaE;
        case 1: return usadaG;
        case 2: return usadaA;
        case 3: return usadaC;
        case 4: return usadaGM;
        case 5: return usadaES;
    }
    return usadaE;
}

int pegar_pergunta()
{
    bool *u = get_usada();

    while(1)
    {
        int i = esp_random() % totalPerguntas;
        if(!u[i])
        {
            u[i] = true;
            return i;
        }
    }
}

// ================= UI =================
void ui_menu()
{
    lcd_set_cursor(0,0);
    lcd_print(" Bem-vindo ao quiz!");

    lcd_set_cursor(1,0);
    lcd_print("Aperte sim e comece.");

    lcd_set_cursor(3,0);
    lcd_print("  ");  // 3 espaços
    lcd_send(1,1);//coração
    lcd_print("  Boa sorte!  ");
    lcd_send(1,1);
}

void ui_select()
{
    lcd_set_cursor(0,0);
    
    lcd_print("Escolha tema:");

    lcd_set_cursor(1,0);
    lcd_print("~");
    if(categoria == 0) lcd_print(" Eletroel.");
    else if(categoria == 1) lcd_print(" Geografia");
    else if(categoria == 2) lcd_print(" Aleatorio");
    else if(categoria == 3) lcd_print(" Culinaria");
    else if(categoria == 4) lcd_print(" Videogame");
    else if(categoria == 5) lcd_print(" Esportess");

    lcd_set_cursor(2,0);
    lcd_print("         ");
    lcd_send(0, 1);
    lcd_print("        ");  // 3 espaços
    

    lcd_set_cursor(3,0);
    lcd_print("SIM conf / NAO troca");
}

void ui_question()
{
    Pergunta *b = get_banco();

    lcd_set_cursor(0,0);
    lcd_print(b[indicePergunta].l1);

    lcd_set_cursor(1,0);
    lcd_print(b[indicePergunta].l2);

    lcd_set_cursor(2,0);


    lcd_set_cursor(3,0);
    lcd_print("SIM=V          NAO=F");
}

void ui_final()
{
    char buf[32];

    lcd_set_cursor(0,0);
    snprintf(buf, sizeof(buf), "    Pontos %d/%d", pontos, totalPerguntas);
    lcd_print(buf);

    lcd_set_cursor(1,0);
    lcd_send(2,1); // ✔

    lcd_set_cursor(2,0);
    lcd_send(3,1); // ❌

    lcd_set_cursor(3,0);
    lcd_print("   SIM volta menu");
}

// ================= MAIN =================
void app_main()
{
    ESP_LOGI(TAG, "START");

    gpio_init();
    lcd_init();

    state = STATE_MENU;

    memset(usadaE, 0, sizeof(usadaE));
    memset(usadaG, 0, sizeof(usadaG));
    memset(usadaA, 0, sizeof(usadaA));

    while(1)
    {
        if(state != last_state)
        {
            lcd_clear();
            last_state = state;
        }

        switch(state)
        {
            case STATE_MENU:
                ui_menu();
                if(botao(BOTAO_SIM)) state = STATE_SELECT;
                break;

            case STATE_SELECT:
                ui_select();

                if(botao(BOTAO_NAO))
                {
                    categoria++;
                    if(categoria > 5) categoria = 0;
                }

                if(botao(BOTAO_SIM))
                {
                    pontos = 0;
                    perguntasRespondidas = 0;

                    memset(usadaE, 0, sizeof(usadaE));
                    memset(usadaG, 0, sizeof(usadaG));
                    memset(usadaA, 0, sizeof(usadaA));
                    memset(usadaC, 0, sizeof(usadaC));
                    memset(usadaGM, 0, sizeof(usadaGM));
                    memset(usadaES, 0, sizeof(usadaES));

                    state = STATE_QUESTION;
                }
                break;

            case STATE_QUESTION:
                perguntasRespondidas++;

                if(perguntasRespondidas > totalPerguntas)
                {
                    state = STATE_FINAL;
                    break;
                }

                indicePergunta = pegar_pergunta();
                state = STATE_WAIT;
                break;

            case STATE_WAIT:
            {
                ui_question();

                bool resp = false;
                bool ok = false;

                int t = 80;

                while(t--)
                {
                    if(botao(BOTAO_SIM)) { resp = true; ok = true; break; }
                    if(botao(BOTAO_NAO)) { resp = false; ok = true; break; }
                    vTaskDelay(pdMS_TO_TICKS(100));
                }

                Pergunta *b = get_banco();

                if(ok)
{
    if(resp == b[indicePergunta].resposta)
    {
        pontos++;
        gpio_set_level(LED_VERDE, 0);
    }
    else
    {
        gpio_set_level(LED_VERMELHO, 0);
    }

    vTaskDelay(pdMS_TO_TICKS(500));

    gpio_set_level(LED_VERDE, 1);
    gpio_set_level(LED_VERMELHO, 1);
}
else
{
    lcd_clear();

    lcd_set_cursor(1,0);
    lcd_print("   TEMPO ESGOTADO");

    vTaskDelay(pdMS_TO_TICKS(800));
 }

  state = STATE_QUESTION;
                break;
            }

            case STATE_FINAL:
                ui_final();
                if(botao(BOTAO_SIM)) state = STATE_MENU;
                break;
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}




