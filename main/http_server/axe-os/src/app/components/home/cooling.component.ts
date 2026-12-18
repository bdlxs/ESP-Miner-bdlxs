import { ChangeDetectionStrategy, Component, Input } from '@angular/core';
import { DecimalPipe, NgIf } from '@angular/common';
import { SystemInfo } from 'src/app/generated';

@Component({
  selector: 'app-cooling',
  standalone: true,
  imports: [DecimalPipe, NgIf],
  changeDetection: ChangeDetectionStrategy.OnPush,
  templateUrl: './cooling.component.html',
  styleUrls: ['./cooling.component.scss']
})
export class CoolingComponent {
  @Input({ required: true }) info!: SystemInfo;

  public thermalPercent(temp: number, limit: number): number {
    return temp > 0 && limit > 0 ? Math.min(100, 100 * temp / limit) : 0;
  }
}
