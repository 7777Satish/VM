#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <SDL3/SDL.h>

#define GRID_W 40
#define GRID_H 30
#define TILE_SIZE 16
#define VRAM_SIZE (GRID_W * GRID_H) // 1200

#define RAM_SIZE 8192
#define MMIO_KEY (RAM_SIZE - VRAM_SIZE - 2) // 6990
#define MMIO_RNG (RAM_SIZE - VRAM_SIZE - 1) // 6991
#define VRAM_BASE (RAM_SIZE - VRAM_SIZE)    // 6992

typedef enum
{
    OP_HLT = 0,
    OP_LDI,
    OP_MOV,
    OP_LD,
    OP_ST,
    OP_ADD,
    OP_ADDI,
    OP_MUL,
    OP_MOD,
    OP_CMPI,
    OP_JMP,
    OP_JZ,
    OP_JNZ,
    OP_JL,
    OP_JG,
    OP_CALL,
    OP_RET,
    OP_WAIT
} Opcode;

typedef struct LabelNode
{
    char *name;
    int location;
    struct LabelNode *next;
} LabelNode;

LabelNode *labels = NULL;
int totalLabels = 0;
char *instructions[8192];
int instructionIndex = 0;
uint32_t bytecode[8192];

void addToLabel(char *name, int loc)
{
    LabelNode *label = (LabelNode *)malloc(sizeof(LabelNode));
    label->name = name;
    label->location = loc;
    label->next = labels;
    labels = label;
    totalLabels++;
}

int getFromLabel(char *name)
{
    LabelNode *label = labels;
    while (label)
    {
        if (!strcasecmp(label->name, name))
        {
            return label->location;
        }
        label = label->next;
    }
    return -1;
}

void printLabels()
{
    LabelNode *label = labels;
    printf("=== LABELS ===\n");
    while (label)
    {
        printf("%s: %d\n", label->name, label->location);
        label = label->next;
    }
}

int parseRegister(char *str)
{
    if (!str)
        return -1;

    if (str[0] == '[')
    {
        return atoi(str + 2);
    }
    else if ((str[0] == 'R' || str[0] == 'r') && str[1] >= '0' && str[1] <= '9')
    {
        return atoi(str + 1);
    }
    else
    {
        return atoi(str);
    }
}

uint32_t pack(int op, int regA, int regB, int imm)
{
    uint32_t instr = ((uint32_t)(op & 0x3F) << 26) |
                     ((uint32_t)(regA & 0x1F) << 21) |
                     ((uint32_t)(regB & 0x1F) << 16) |
                     ((uint32_t)(imm & 0xFFFF));

    return instr;
}

int key = 0;

SDL_Window *window;
SDL_Renderer *renderer;
void render_vram(int *RAM, int vram_addr)
{
    for (int y = 0; y < GRID_H; y++)
    {
        for (int x = 0; x < GRID_W; x++)
        {
            int cell = RAM[vram_addr + y * GRID_W + x];
            SDL_FRect rect = {
                (float)(x * TILE_SIZE),
                (float)(y * TILE_SIZE),
                (float)TILE_SIZE,
                (float)TILE_SIZE};

            if (cell >= 10 && cell <= 45)
            {
                SDL_SetRenderDrawColor(renderer, 15, 15, 15, 255);
                SDL_RenderFillRect(renderer, &rect);

                char ch[2] = {0, 0};
                ch[0] = (cell <= 19) ? ('0' + (cell - 10)) : ('A' + (cell - 20));

                // Center 8x8 text inside the tile
                float pad = (TILE_SIZE - 8) / 2.0f;
                SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
                SDL_RenderDebugText(renderer, rect.x + pad, rect.y + pad, ch);
            }
            else
            {
                if (cell == 0)
                    SDL_SetRenderDrawColor(renderer, 18, 22, 32, 255); // Desktop BG
                else if (cell == 1)
                    SDL_SetRenderDrawColor(renderer, 0, 180, 100, 255); // Green
                else if (cell == 2)
                    SDL_SetRenderDrawColor(renderer, 0, 240, 140, 255); // Bright Mint
                else if (cell == 3)
                    SDL_SetRenderDrawColor(renderer, 240, 70, 80, 255); // Coral Red
                else if (cell == 4)
                    SDL_SetRenderDrawColor(renderer, 30, 38, 54, 255); // Window / Bar BG
                else if (cell == 5)
                    SDL_SetRenderDrawColor(renderer, 59, 130, 246, 255); // Modern OS Blue
                else if (cell == 6)
                    SDL_SetRenderDrawColor(renderer, 45, 55, 72, 255); // Card / Border
                SDL_RenderFillRect(renderer, &rect);
            }
        }
    }

    SDL_RenderPresent(renderer);
}

int poll_keyboard(void)
{
    return key;
}

int main(void)
{
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
    window = SDL_CreateWindow("VM", GRID_W * TILE_SIZE, GRID_H * TILE_SIZE, SDL_WINDOW_RESIZABLE);
    renderer = SDL_CreateRenderer(window, NULL);

    int REGISTERS[32] = {0};
    int RAM[RAM_SIZE] = {0};

    FILE *f = fopen("programs/snake.asm", "r");

    if (fseek(f, 0, SEEK_END) != 0)
    {
        perror("fseek programs/snake.asm");
        fclose(f);
        return EXIT_FAILURE;
    }

    long file_size = ftell(f);
    if (file_size < 0)
    {
        perror("ftell programs/snake.asm");
        fclose(f);
        return EXIT_FAILURE;
    }

    if ((uintmax_t)file_size >= SIZE_MAX)
    {
        fprintf(stderr, "programs/snake.asm is too large to read\n");
        fclose(f);
        return EXIT_FAILURE;
    }

    if (fseek(f, 0, SEEK_SET) != 0)
    {
        perror("fseek programs/snake.asm");
        fclose(f);
        return EXIT_FAILURE;
    }

    size_t len = (size_t)file_size;
    char *source = malloc(len + 1);
    if (source == NULL)
    {
        perror("malloc");
        fclose(f);
        return EXIT_FAILURE;
    }

    size_t bytes_read = fread(source, 1, len, f);
    if (bytes_read != len)
    {
        if (ferror(f))
        {
            perror("fread programs/snake.asm");
        }
        else
        {
            fprintf(stderr, "Unexpected end of programs/snake.asm\n");
        }
        free(source);
        fclose(f);
        return EXIT_FAILURE;
    }

    source[len] = '\0';
    if (fclose(f) != 0)
    {
        perror("fclose programs/snake.asm");
        free(source);
        return EXIT_FAILURE;
    }

    int i = 0;

    char *line = malloc(1025);
    int lineInd = 0;
    int lineLen = 1024;

    while (i < len)
    {

        while (source[i] != '\n' && source[i] != '\0')
        {
            if (source[i] == ';')
            {
                while (source[i] != '\n' && source[i] != '\0')
                {
                    i++;
                }
                continue;
            }

            if (i != 0 && source[i] == ' ' && source[i - 1] == ' ')
            {
                i++;
                continue;
            }

            line[lineInd++] = source[i];

            i++;
        }

        while (lineInd > 0 && (line[lineInd - 1] == ' ' || line[lineInd - 1] == '\t' || line[lineInd - 1] == '\r'))
        {
            lineInd--;
        }

        if (lineInd != 0)
        {
            line[lineInd] = '\0';

            if (line[lineInd - 1] == ':')
            {
                char *instruction = malloc(lineInd + 1);
                strcpy(instruction, line);
                instruction[lineInd - 1] = '\0';
                addToLabel(instruction, instructionIndex);
            }
            else
            {
                char *instruction = malloc(lineInd + 1);
                strcpy(instruction, line);
                instruction[lineInd] = '\0';
                instructions[instructionIndex++] = instruction;
            }

            lineInd = 0;
        }

        i++;
    }

    // printLabels();

    int ind = 0;
    while (ind < instructionIndex)
    {
        char *insruction = instructions[ind];
        char *op = strtok(insruction, " ");

        if (!op)
        {
            ind++;
            continue;
        }

        char *arg1 = strtok(NULL, ", ");
        char *arg2 = strtok(NULL, ", ");

        // --- Immediate & Data Movement ---
        if (!strcasecmp(op, "LDI"))
        {
            bytecode[ind] = pack(OP_LDI, parseRegister(arg1), 0, (int16_t)atoi(arg2));
        }
        else if (!strcasecmp(op, "MOV"))
        {
            bytecode[ind] = pack(OP_MOV, parseRegister(arg1), parseRegister(arg2), 0);
        }
        else if (!strcasecmp(op, "LD"))
        {
            // LD R0, [R15]
            bytecode[ind] = pack(OP_LD, parseRegister(arg1), parseRegister(arg2), 0);
        }
        else if (!strcasecmp(op, "ST"))
        {
            // ST [R0], R1
            bytecode[ind] = pack(OP_ST, parseRegister(arg1), parseRegister(arg2), 0);
        }

        // --- Arithmetic ---
        else if (!strcasecmp(op, "ADD"))
        {
            bytecode[ind] = pack(OP_ADD, parseRegister(arg1), parseRegister(arg2), 0);
        }
        else if (!strcasecmp(op, "ADDI"))
        {
            bytecode[ind] = pack(OP_ADDI, parseRegister(arg1), 0, (int16_t)atoi(arg2));
        }
        else if (!strcasecmp(op, "MUL"))
        {
            bytecode[ind] = pack(OP_MUL, parseRegister(arg1), parseRegister(arg2), 0);
        }
        else if (!strcasecmp(op, "MOD"))
        {
            bytecode[ind] = pack(OP_MOD, parseRegister(arg1), parseRegister(arg2), 0);
        }

        // --- Comparison & Control Flow ---
        else if (!strcasecmp(op, "CMPI"))
        {
            bytecode[ind] = pack(OP_CMPI, parseRegister(arg1), 0, (int16_t)atoi(arg2));
        }
        else if (!strcasecmp(op, "JMP"))
        {
            bytecode[ind] = pack(OP_JMP, 0, 0, (int16_t)getFromLabel(arg1));
        }
        else if (!strcasecmp(op, "JZ"))
        {
            bytecode[ind] = pack(OP_JZ, 0, 0, (int16_t)getFromLabel(arg1));
        }
        else if (!strcasecmp(op, "JNZ"))
        {
            bytecode[ind] = pack(OP_JNZ, 0, 0, (int16_t)getFromLabel(arg1));
        }
        else if (!strcasecmp(op, "JL"))
        {
            bytecode[ind] = pack(OP_JL, 0, 0, (int16_t)getFromLabel(arg1));
        }
        else if (!strcasecmp(op, "JG"))
        {
            bytecode[ind] = pack(OP_JG, 0, 0, (int16_t)getFromLabel(arg1));
        }
        else if (!strcasecmp(op, "CALL"))
        {
            bytecode[ind] = pack(OP_CALL, 0, 0, (int16_t)getFromLabel(arg1));
        }
        else if (!strcasecmp(op, "RET"))
        {
            bytecode[ind] = pack(OP_RET, 0, 0, 0);
        }

        // --- System / Timing ---
        else if (!strcasecmp(op, "WAIT"))
        {
            bytecode[ind] = pack(OP_WAIT, 0, 0, (int16_t)atoi(arg1));
        }
        else if (!strcasecmp(op, "HLT"))
        {
            bytecode[ind] = pack(OP_HLT, 0, 0, 0);
        }
        else
        {
            fprintf(stderr, "Unknown opcode at line %d: %s\n", i, op);
            return EXIT_FAILURE;
        }

        ind++;
    }

    int pc = 0;
    int cmp_flag = 0;
    int call_stack[256];
    int sp = 0;
    int running = 1;
    SDL_Event event;

    // VM

    while (running && pc < instructionIndex)
    {
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT)
            {
                running = 0;
            }
            else if (event.type == SDL_EVENT_KEY_DOWN)
            {
                if (event.key.key == SDLK_UP || event.key.key == SDLK_W)
                    key = 1;
                else if (event.key.key == SDLK_DOWN || event.key.key == SDLK_S)
                    key = 2;
                else if (event.key.key == SDLK_LEFT || event.key.key == SDLK_A)
                    key = 3;
                else if (event.key.key == SDLK_RIGHT || event.key.key == SDLK_D)
                    key = 4;
            }
            else if (event.type == SDL_EVENT_KEY_UP)
            {
                if ((event.key.key == SDLK_UP || event.key.key == SDLK_W) && key == 1)
                    key = 0;
                else if ((event.key.key == SDLK_DOWN || event.key.key == SDLK_S) && key == 2)
                    key = 0;
                else if ((event.key.key == SDLK_LEFT || event.key.key == SDLK_A) && key == 3)
                    key = 0;
                else if ((event.key.key == SDLK_RIGHT || event.key.key == SDLK_D) && key == 4)
                    key = 0;
            }
        }
        uint32_t instr = bytecode[pc++];
        int op = (instr >> 26) & 0x3F;
        int regA = (instr >> 21) & 0x1F;
        int regB = (instr >> 16) & 0x1F;
        int imm = (int16_t)(instr & 0xFFFF);

        switch (op)
        {
        case OP_LDI:
            REGISTERS[regA] = imm;
            break;
        case OP_MOV:
            REGISTERS[regA] = REGISTERS[regB];
            break;
        case OP_LD:
        {
            int addr = REGISTERS[regB];
            if (addr == MMIO_KEY)
                REGISTERS[regA] = poll_keyboard();
            else if (addr == MMIO_RNG)
                REGISTERS[regA] = rand() % VRAM_SIZE;
            else
                REGISTERS[regA] = RAM[addr];
            break;
        }
        case OP_ST:
            RAM[REGISTERS[regA]] = REGISTERS[regB];
            break;

        case OP_ADD:
            REGISTERS[regA] += REGISTERS[regB];
            break;
        case OP_ADDI:
            REGISTERS[regA] += imm;
            break;
        case OP_MUL:
            REGISTERS[regA] *= REGISTERS[regB];
            break;
        case OP_MOD:
            REGISTERS[regA] %= REGISTERS[regB];
            break;

            if (cmp_flag == 0)
                pc = imm;
            break;
        case OP_CMPI:
            cmp_flag = REGISTERS[regA] - imm;
            break;
        case OP_JMP:
            pc = imm;
            break;
        case OP_JZ:
            if (cmp_flag == 0)
                pc = imm;
            break;
        case OP_JNZ:
            if (cmp_flag != 0)
                pc = imm;
            break;
        case OP_JL:
            if (cmp_flag < 0)
                pc = imm;
            break;
        case OP_JG:
            if (cmp_flag > 0)
                pc = imm;
            break;

        case OP_CALL:
            call_stack[sp++] = pc;
            pc = imm;
            break;
        case OP_RET:
            pc = call_stack[--sp];
            break;

        case OP_WAIT:
            render_vram(RAM, REGISTERS[10]);
            SDL_Delay(imm);
            break;
        case OP_HLT:
            render_vram(RAM, REGISTERS[10]);
            printf("GAME OVER!\n");
            running = 0;
            break;
        }
    }

    free(source);
}