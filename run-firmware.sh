#!/bin/bash

# Script para executar o firmware do Cofre Inteligente
# Este script automatiza todo o processo de setup e execução

set -e  # Para a execução se houver erro

echo "🔐 Cofre Inteligente - Script de Execução"
echo "=========================================="
echo ""

# Cores para output
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
RED='\033[0;31m'
NC='\033[0m' # No Color

# Função para verificar se comando existe
command_exists() {
    command -v "$1" >/dev/null 2>&1
}

# 1. Verificar dependências
echo "📋 Verificando dependências..."

if ! command_exists docker; then
    echo -e "${RED}❌ Docker não encontrado. Instale o Docker primeiro.${NC}"
    exit 1
fi

if ! command_exists docker-compose && ! docker compose version >/dev/null 2>&1; then
    echo -e "${RED}❌ Docker Compose não encontrado. Instale o Docker Compose primeiro.${NC}"
    exit 1
fi

if ! command_exists pio; then
    echo -e "${RED}❌ PlatformIO não encontrado. Instale o PlatformIO primeiro.${NC}"
    exit 1
fi

echo -e "${GREEN}✓ Todas as dependências instaladas${NC}"
echo ""

# 2. Verificar arquivo .env
if [ ! -f .env ]; then
    echo -e "${YELLOW}⚠ Arquivo .env não encontrado. Criando a partir do template...${NC}"
    cp .env.example .env
    echo -e "${YELLOW}⚠ IMPORTANTE: Edite o arquivo .env com suas credenciais da Twilio e configurações.${NC}"
    echo -e "${YELLOW}⚠ Depois execute este script novamente.${NC}"
    exit 0
fi

echo -e "${GREEN}✓ Arquivo .env encontrado${NC}"
echo ""

# 3. Subir o backend
echo "🚀 Subindo o backend com Docker..."
docker compose up --build -d

if [ $? -eq 0 ]; then
    echo -e "${GREEN}✓ Backend iniciado com sucesso em http://localhost:3000${NC}"
else
    echo -e "${RED}❌ Erro ao iniciar o backend${NC}"
    exit 1
fi

# Aguardar o backend ficar pronto
echo "⏳ Aguardando backend ficar pronto..."
sleep 3
echo ""

# 4. Compilar o firmware
echo "🔨 Compilando o firmware com PlatformIO..."
pio run

if [ $? -eq 0 ]; then
    echo -e "${GREEN}✓ Firmware compilado com sucesso${NC}"
else
    echo -e "${RED}❌ Erro ao compilar o firmware${NC}"
    docker compose down
    exit 1
fi
echo ""

# 5. Instruções para o simulador
echo "=========================================="
echo -e "${GREEN}✅ Preparação concluída com sucesso!${NC}"
echo ""
echo "📱 Para iniciar o simulador Wokwi:"
echo "1. Abra o VS Code nesta pasta"
echo "2. Pressione Ctrl+Shift+P (ou Cmd+Shift+P no Mac)"
echo "3. Digite: 'Wokwi: Start Simulator'"
echo "4. Pressione Enter"
echo ""
echo "📊 Para visualizar os logs do backend:"
echo "   docker compose logs -f"
echo ""
echo "🛑 Para parar o backend:"
echo "   docker compose down"
echo ""
echo "🔐 Senha padrão do cofre: 1234#"
echo "=========================================="
