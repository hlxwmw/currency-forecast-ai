# currency-forecast-ai
Вебзастосунок для аналізу валютного ринку та прогнозування курсів валют з AI

## Запуск локально

Потрібно: Docker Desktop.

```
copy backend\.env.example backend\.env
docker compose up --build
```

- API та документація: http://localhost:8000/docs
- PostgreSQL + pgvector: localhost:5432 (postgres / postgres, база `currency`)
